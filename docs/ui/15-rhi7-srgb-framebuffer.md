# RHI7：sRGB framebuffer 架构规范

> 版本：**rev.2**（rev.0 架构审查 REJECT：基线引用、错误码、混合语义、后端映射、钩子位置与测试判据逐条闭合；rev.1 PASS；rev.2 实现回写）
> 基线：`docs/ui/11-rhi-architecture.md` §1.3 / RHI-D12（sRGB 延后项）与 `docs/ui/12` E8、
> `docs/ui/13` §1.2。MSAA 仍单独延后。
> 目标：以 additive color format 方式引入 sRGB 编码 framebuffer，定义独立的 G1-sRGB
> 判据，不削弱现有 `kRgba8Unorm` 逐像素一致契约。
> 状态：架构审查 rev.1 PASS；实现、代码审计、代码审查与本地全量验证闭合，**DEPLOYED_OK**。

---

## 0. 问题与裁决

RHI1-RHI6 只使用 `CtRhiPixelFormat::kRgba8Unorm`，目标是「后端无关、逐字节可比」。
硬件 sRGB attachment 会把线性/编码转换与混合语义交给驱动，在 D3D11 / GL / Ref 上产生
不可控差异。RHI7 因此选择**确定性编码契约**：

- framebuffer 存储仍是 8-bit UNORM 字节；
- 上层颜色按 linear premultiplied 输入；
- 当 target format 为 sRGB 时，RHI 在写入前显式执行 `linear -> sRGB` 编码；
- blending 在编码字节空间进行（项目自定义语义，三端一致）；
- readback / present 不引入隐式硬件解码。

这不是硬件 sRGB attachment 方案；它优先保证 G1 与 Null 捕获语义。硬件 sRGB 若未来需要，
另立 RHI7b，不得静默改变本版判据。

| ID | 裁决 |
|----|------|
| S1 | 新增 `CtRhiPixelFormat::kRgba8UnormSrgb = 2`，旧枚举值 0/1 不变 |
| S2 | G1 继续仅约束 `kRgba8Unorm`；新增 G1-sRGB 只比较 **最终编码字节** |
| S3 | 编码发生在 RHI 写入路径；paint backend 不感知 format，继续输出 premultiplied linear 字节 |
| S4 | 对 sRGB 目标，RGB 按 `encodePremultiplied()` 转换后再写入/混合；alpha 不转换 |
| S5 | readback 返回与 framebuffer 同编码的字节；线性值由调用方显式 `srgbToLinear8()` |
| S6 | 不启用 `GL_FRAMEBUFFER_SRGB`，不创建 D3D11 sRGB RTV/SRV；MSAA 仍延后 |

---

## 1. 范围矩阵

| 层 | 内容 | 是否改动 |
|----|------|----------|
| RHI core | 新增枚举值、转换函数、格式校验 | 是 |
| Null device | capture 记录 format，字节不变 | 是 |
| Ref device | 新增编码写入路径 | 是 |
| D3D11 | 仍用 UNORM texture/RTV，写入前编码顶点色；staging 按 format tag 返回 | 是 |
| OpenGL | 仍用 `GL_RGBA8`，`GL_FRAMEBUFFER_SRGB` 保持关闭；写入前编码顶点色 | 是 |
| paint backend | 不感知 format，不改颜色管线 | 否 |
| present | 不改 1-v 镜像 / swap chain 生命周期 | 否 |
| UI / event / thread | 无依赖 | 否 |

---

## 2. 详细设计

### D1：枚举与转换函数

`ct_render_device.h`：

```cpp
enum class CtRhiPixelFormat : std::uint8_t {
    kRgba8Unorm = 0,
    kR8Unorm = 1,
    kRgba8UnormSrgb = 2,
};
```

`ct_render_device.h/.cpp` 新增公开纯函数（非成员，便于单测）：

```cpp
std::uint8_t linearToSrgb8(std::uint8_t linear) noexcept;
std::uint8_t srgbToLinear8(std::uint8_t srgb) noexcept;
std::uint32_t encodePremultiplied(std::uint32_t rgba) noexcept;
```

- `linearToSrgb8`：IEC 61966-2-1 分段公式，`int(x + 0.5)` half-up 舍入，0/255 直通。
- `srgbToLinear8`：逆公式，half-up 舍入。
- `encodePremultiplied`：alpha=0 返回 0；否则对 R/G/B 解预乘、编码、再乘 alpha 并 half-up 舍入，alpha 原样保留。

黄金表（T1 必须逐项断言）：

| linear | 0 | 1 | 2 | 12 | 16 | 47 | 48 | 63 | 64 | 100 | 127 | 128 | 188 | 200 | 254 | 255 |
|--------|---|---|---|----|----|----|----|----|----|-----|-----|-----|-----|-----|-----|-----|
| sRGB  | 0 | 13 | 22 | 61 | 71 | 119 | 120 | 136 | 137 | 168 | 187 | 188 | 223 | 229 | 255 | 255 |

### D2：纹理创建与 format 校验

`CtRhiTextureDesc` 不变。未知 format 一律返回 `CtRhiError::kUnsupportedFormat`
（复用 `ct_rhi_types.h:71/81` 既有错误码，不引入新值）。

必须补齐的现有二值分支：

- `src/rhi/ct_render_device_ref.cpp`：`createTexture` 校验与 `createPipeline` 校验；
- `src/rhi/gl/ct_render_device_gl.cpp`：`internalFormat/format` 三元式、上传 bpp、pipeline 校验；
- `src/rhi/d3d11/ct_render_device_d3d11.cpp`：texture/pipeline 格式选择；
- `src/rhi/null/ct_render_device_null.cpp`：format 记录与校验。

paint backend 的 format 保持硬编码 `kRgba8Unorm`；RHI7 只通过 `CtRhiTextureDesc.format`
和具体后端测试钩子驱动，不新增 paint backend format 入口。

### D3：Null device format 捕获

Null device 仍不改变捕获字节。`beginFrame(CtRhiTexture* target)` 从 target 的 desc 记录
`m_capturedFormat`；无 target 时保持 `kRgba8Unorm`。

具体后端各提供**一个**测试钩子（不放入基类，遵守 `docs/ui/14` §5 纪律）：

```cpp
CtRhiPixelFormat capturedFormatForTest() const noexcept;
```

Null/Ref/GL/D3D11 各自实现；语义为「最近一次 beginFrame 的 color target format」。
不使用 `activeTargetFormatForTest()` 或 `capturedFormat()` 双命名。

### D4：Ref device 编码写入

Ref 后端沿用现有像素缓冲与 premultiplied alpha 混合逻辑；当 color target 为 sRGB 时，
在混合前对每个顶点颜色调用 `encodePremultiplied()`，并写入编码后的字节。
这与 D3D11/GL 的 CPU 侧编码路径一致，避免驱动差异。

`readRenderTarget()` 按 target format 返回 `format` 字段：sRGB 目标返回
`kRgba8UnormSrgb`，字节为编码值；`kR8Unorm` 与旧行为一致。

### D5：D3D11 映射

- color target / RTV / readback staging：仍使用 `DXGI_FORMAT_R8G8B8A8_UNORM`；
- `uploadVertices()` 在 target format 为 sRGB 时对每个顶点 RGBA 调用 `encodePremultiplied()`；
- 不创建 sRGB SRV；color target 不作为采样纹理使用（pipeline `sampleTexture=true`
  且 target 为 sRGB 时返回 `kUnsupportedFormat`）；
- blit 到 swap chain 仍是 RHI3 的 `CopyResource`，格式不变；
- staging 缓存失效条件扩展为「尺寸变化或 format 变化」，避免复用错格式缓冲。

### D6：OpenGL 映射

- color target：`GL_RGBA8`（与旧路径相同）；**不启用** `GL_FRAMEBUFFER_SRGB`；
- `uploadVertices()` 在 target format 为 sRGB 时执行 `encodePremultiplied()`；
- glyph atlas 仍用 `GL_R8` / `GL_RGBA8`，不受 sRGB flag 影响；
- present shader 只做 `1-v` 镜像，不增加 gamma 变换（src 已经是编码字节）；
- `glReadPixels` 与 `out.format` 按 target format 返回，字节不做隐式转换。

### D7：trace 与诊断

`surfaceId` 与 `CtRhiPhase` 完全沿用 RHI6。format 只通过具体后端的
`capturedFormatForTest()` 观测，不写 trace、不改公开事件语义。

### D8：线程亲和

沿用 RHI3/RHI5/RHI6：设备归属创建线程，foreign thread 调用在 release 降级为错误、
debug 触发 assert。format 切换不新增跨线程路径。

---

## 3. 测试矩阵

| ID | 目标 | 判据 |
|----|------|------|
| T1 | rhi_tests | D1 黄金表逐项断言；单调性；端点；逆函数往返容差 ≤1 |
| T2 | rhi_tests | Ref `encodePremultiplied` 对 alpha=0/64/255 的确定性结果 |
| T3 | rhi_tests | G1-sRGB：Ref 对固定 quad 输出与预期编码字节逐像素一致 |
| T4 | rhi_d3d11_tests | D3D11 sRGB target 与 Ref G1-sRGB 对照；GPU 不可用时按既有 77-skip 契约跳过 |
| T5 | rhi_gl_tests / rhi_gl_present_tests | GL sRGB target 与 Ref 对照；present 镜像不变；GPU 不可用时按 77-skip 跳过 |
| T6 | rhi_tests | 旧 `kRgba8Unorm` G1 用例零修改且全绿 |
| T7 | rhi_tests | 未知 format 返回 `kUnsupportedFormat`，`outId`/target 不产生部分状态 |

T3/T4/T5 统一使用编码字节比较；线性化只由 T1 工具单独验证。
GPU 目标 skip 是 `docs/ui/11` §8.1 的既有契约，不算失败也不降级判据。

---

## 4. 施工清单

| 阶段 | 文件 | 内容 |
|------|------|------|
| C1 | `src/rhi/ct_render_device.h/.cpp` | 枚举值、三个转换函数、黄金表单测 |
| C2 | `src/rhi/null/*` | format 捕获与 `capturedFormatForTest()` |
| C3 | `src/rhi/ct_render_device_ref.cpp` | 编码写入与目标 format 返回 |
| C4 | `src/rhi/d3d11/*` | 顶点编码、staging 缓存失效、format 钩子 |
| C5 | `src/rhi/gl/*` | 顶点编码、`GL_FRAMEBUFFER_SRGB` 保持关闭、format 钩子 |
| C6 | `tests/rhi/*` | T1-T7 |
| C7 | `docs/ui/11`、`docs/ui/12`、`docs/ui/13`、`docs/status.md`、`README.md` | 关闭 sRGB 延后项，RHI7 `DEPLOYED_OK` |

流程：**架构审查 → 编码 → 代码审计 → 修复 → 代码审查 → 测试稳定性 → 文档回写**。

---

## 5. 验收判据

1. 架构审查 PASS。
2. 全量构建 + `ctest` 18/18 全绿；新增用例纳入既有目标，不新增 `add_test`。
3. CI/Portable/Quality 在 sRGB 改动后保持全绿。
4. `kRgba8Unorm` 既有 G1 用例零修改且全绿。
5. 无 [MUST] 审计项；[WARN] 修复或注明豁免。
6. 回写 `docs/ui/11` RHI-D12 与 §1.3、`docs/ui/12` E8 与 §1.2、
   `docs/ui/13` §1.2：sRGB 落地，MSAA 继续延后。

---

## 6. 风险与缓解

| 风险 | 缓解 |
|------|------|
| 编码空间混合与硬件 sRGB 不同 | S4 明确为项目契约；三端统一 CPU 编码 + UNORM 混合，不启用硬件 sRGB |
| readback 被驱动隐式转换 | D5/D6 固定 UNORM staging/readPixels，T4/T5 验证 |
| present 二次 gamma | src 已是编码字节，shader 不变 |
| 旧 G1 语义被污染 | sRGB 使用独立枚举值与 G1-sRGB 判据，旧用例不改 |

---

## 7. 实现回写（2026-11-28）

1. C1-C6 全部落地：核心转换函数 / Null+Ref（`af50462`）/ D3D11（`e551840`）/
   GL（`4a904cb`）四端使用同一份 `encodePremultiplied()` 与同一批黄金判据。
2. 全量构建通过；`ctest` **18/18** 全绿。用例数：`rhi_tests` 71（RHI7 落地时；
   C 增加零分配/长稳用例后为 74）、
   `rhi_d3d11_tests` 11、`rhi_gl_tests` 27、`rhi_gl_present_tests` 11；T1-T7
   全部纳入既有目标，没有新增 `add_test`。
3. RHI7 落地当时未改动 CI workflow；GPU 目标按既有开关与 77-skip 契约处理。
   本地全量验证通过。后续 P3 已在 `ci.yml` 新增独立 GPU job（见 `docs/quality/02`）。
4. `kRgba8Unorm` 既有 G1 用例零修改且全绿；新增 G1-sRGB 只比较最终编码字节。
5. 代码审计分轮执行（核心 / C2-C3 / C4 / C5）：无 [MUST]，[WARN] 全部修复；
   代码审查逐轮 PASS。
6. 回写 `docs/ui/11` RHI-D12 与 §1.3、`docs/ui/12` §1.2/E8、`docs/ui/13` §1.2、
   `docs/status.md`、`README.md`、`docs/ui/README.md`：sRGB 落地，MSAA 继续延后。

---

DEPLOYED_OK
