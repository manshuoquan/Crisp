# RHI6：多窗口 present 与共享顶点缓冲（架构规范）

> 版本：**rev.1**（rev.0 架构审查 CONDITIONAL：1 MUST + 6 WARN 已闭合）。
> 基线：`docs/ui/11-rhi-architecture.md` §13 开放问题 7（多窗口顶点缓冲共享，首版每后端独立）、
> `docs/ui/13-rhi5-window-presentation.md` §1.2（多窗口 / 共享顶点缓冲延后裁决）。
> 目标：在不破坏 RHI1-RHI5 任何公开契约的前提下，让**一个设备**服务多个借来的窗口，
> 并让这些窗口共享设备唯一的 streaming vertex buffer，避免 `1.25 MB × 窗口数` 的重复分配。
> 状态：架构审查 rev.1 PASS；实现/审计/代码审查闭合，**DEPLOYED_OK**。

> **rev.0 → rev.1**：保留 `kPresentFailed.aux0 = CtRhiError` 的既有 trace 语义，surfaceId 写入 `aux1`；
> 补全错误码集合与失败注入；定义 id 不回收及 primary 别名规则；要求 register+select 组合事务失败回滚；
> GL/D3D11 对称补活动目标注销顺序；把不可判定的测试判据改为诊断计数 + `readRenderTarget` G1 比对。

---

## 1. 背景与问题

RHI5 已经让 GL 设备能借入单个 `HWND` 并完成窗口 present；D3D11 在 RHI3 已有单窗口
swap chain。当前 `CtRenderDevice::attachSurface()` 只接受一个原生窗口句柄，多窗口场景只能
创建多个设备，而每个设备都拥有自己的 streaming vertex buffer（doc11 §12 风险登记：
4 窗口 ≈ 5 MB，32 位地址空间紧张）。

本版把“多窗口”定义为**同一设备上的多个 present target**，而不是“多个设备各自一个窗口”。
后者继续可用，但不是本规范要优化的路径。

### 1.1 范围（in scope）

1. 一个设备注册多个借来的原生窗口目标（GL：多个 WGL drawable；D3D11：多个 swap chain）。
2. 显式选择当前活动目标；`blit()` / `present()` 只作用于活动目标。
3. 同一设备的所有窗口共享设备唯一的 streaming vertex buffer；禁止 per-surface 顶点缓冲。
4. 保持 RHI4 离屏语义：无活动目标时 `blit()` / `present()` 仍是成功的 no-op。
5. 保持 RHI-D14：`present()` 仍是唯一的 Present / SwapBuffers 调用点。

### 1.2 不在范围（out of scope）

| 候选 | 延后理由 |
|------|----------|
| MSAA | 与 G1“逐像素一致”冲突，`kMsaa` 仍返回 false |
| 硬件 sRGB attachment | RHI7 已以 additive format 落地（docs/ui/15 `DEPLOYED_OK`）：CPU 编码 + UNORM 存储，G1-sRGB 独立；不启用硬件 sRGB |
| D3D12 / Vulkan | 新后端，需独立设备抽象扩展 |
| 跨设备共享顶点缓冲 | 跨后端/跨上下文所有权复杂；本版先解决“每窗口一设备”的内存放大 |
| 窗口 owns 设备 | 仍由调用方拥有 HWND，RHI 只借用 |

---

## 2. 设计原则

1. **Additive API**：不修改任何已存在的虚函数签名；新增接口全部提供基类默认实现，旧后端零改动仍可编译。
2. **单一 Present 点**：不新增 `presentTo(id)`；选择目标与执行 present 分离。
3. **所有权明确**：HWND 由调用方拥有；每个目标独占自己创建的 HDC/swap chain，设备析构时全部释放。
4. **失败零残留**：注册目标先建临时状态，全部成功后才提交；任一失败分支回滚到注册前状态。
5. **热路径零堆分配**：`selectSurface` 只切换活动指针；`uploadVertices` / `draw` / `present` 不分配。
6. **逐像素一致**：同一命令流在多个目标上复现同一像素结果；不引入 MSAA/sRGB/过滤变化。

---

## 3. 现状核查

| 现状 | 位置 | 影响 |
|------|------|------|
| `CtRenderDevice` 只有一个 `attachSurface` / `detachSurface` | `ct_render_device.h:150-151` | 无多目标表达，需新增接口 |
| 设备拥有一个 streaming vertex buffer，`uploadVertices` 以 DISCARD 写入 | `ct_render_device.h:167-172` | 天然可跨目标共享，无需 per-surface 缓冲 |
| GL 通过 `wglMakeCurrent(presentDc, coreCtx)` 切换 drawable | `docs/ui/13` §5.1 | 多目标需要在 `selectSurface` 中复用该机制 |
| D3D11 `recreateSwapChain()` 每个 HWND 一条链，BITBLT + 经典 `Present()` | `ct_render_device_d3d11.h:75-84` | 多目标 = 多条链，不能为同一 HWND 重建第二条 |
| `CtRhiTraceRecord` 有 `aux0/aux1` 两个 phase-specific 字段 | `ct_rhi_trace.h:37-42` | 可直接记录 `surfaceId`，无需改 trace 结构 |
| GL 每线程仅一个 live device（I1） | `ct_render_device_gl.h:10-11` | 促使多窗口走“一设备多目标”而非“多设备” |

---

## 4. 核心决策

### D1：目标标识与保留值

```cpp
using CtRhiSurfaceId = std::uint32_t;
constexpr CtRhiSurfaceId kPrimarySurfaceId = 0;        // 旧 attachSurface 对应目标
constexpr CtRhiSurfaceId kNoSurfaceId = 0xFFFFFFFFu;   // 离屏 / 无活动目标
```

- `kPrimarySurfaceId` 是**旧接口的别名**（指向当前 primary），不是新注册返回的真实 id。
- 内部真实 id 从 1 递增，整个设备生命周期内**不回收、不复用**；第一次注册同时成为 primary，
  别名 0 指向它。注销 primary 后别名清空；后续注册获得新的真实 id 并成为新 primary。
- 上限 `kMaxSurfaces = 4`（doc11 §12 的 4 窗口预算，按真实 id 计数）。
- 重复注册同一个 native 句柄返回已存在 id 且 `kOk`，**不创建第二个 DC/swap chain**。
  这是 DXGI“一窗口一链”的硬约束，也避免 GL 对同一 HWND 重复 `GetDC`。
- `registerSurface()` 失败时 `outId` 必须写为 `kNoSurfaceId`，调用方不得假设任何 id 有效。

### D2：新增公开 API（全部非纯虚）

```cpp
virtual CtRhiError registerSurface(const CtRhiSurfaceHandle& h,
                                    CtRhiSurfaceId& outId) noexcept;
virtual CtRhiError unregisterSurface(CtRhiSurfaceId id) noexcept;
virtual CtRhiError selectSurface(CtRhiSurfaceId id) noexcept;
```

基类默认实现（`src/rhi/ct_render_device_factory.cpp`，不 inline）：

| 方法 | 默认行为 |
|------|----------|
| `registerSurface` | 调用 `attachSurface(h)`，成功后 `outId = kPrimarySurfaceId` |
| `unregisterSurface` | `id == kPrimarySurfaceId` → `detachSurface()` + `kOk`；其他 → `kUnsupportedOperation` |
| `selectSurface` | `kPrimarySurfaceId` → `kOk`；`kNoSurfaceId` → `detachSurface()` + `kOk`；其他 → `kUnsupportedOperation` |

因此 Null / Ref / 未升级后端保持原行为；调用多目标接口得到诚实的 `kUnsupportedOperation`，
而不是崩溃或静默成功。

### D3：旧接口的兼容映射（不改变签名）

- `attachSurface(h)`：GL/D3D11 实现改为 `registerSurface(h, id)` + `selectSurface(id)` 的语义包装；
  若 `selectSurface` 失败且本次 `registerSurface` 新建了目标，必须立即回滚该目标再返回错误；
  重复句柄复用不回滚。内部仍保持现有错误码（非法 HWND → `kSurfaceNotAttached`，
  创建失败 → `kSwapChainFailure`）。
- `detachSurface()`：先 `selectSurface(kNoSurfaceId)`，再 `unregisterSurface(kPrimarySurfaceId)`；
  其他已注册目标不受影响。
- `blitColorTargetToBackbuffer()` / `present()`：作用于**当前活动目标**；无活动目标时按 RHI4 返回 `kOk` no-op。
- `resizeTarget(w,h)`：只调整当前活动目标；调整非活动目标需先 `selectSurface(id)`。

### D4：共享顶点缓冲

- 一个设备只有一个 streaming vertex buffer 和一个 stream VAO/input layout；该事实在所有目标间共享。
- 禁止按 surface 建立顶点缓冲/cache；GL 的 present quad 是**present 专用**且**每设备一份**，
  不属于几何缓冲，RHI5 已如此实现。
- 切换目标不触发额外 `uploadVertices()`；同一批已上传几何可供多个目标连续 present。
- 为回归验证，GL/D3D11 具体类增加非基类诊断钩子
  `std::uint64_t uploadVerticesCallCountForTest() const noexcept` 与
  `std::size_t registeredSurfaceCountForTest() const noexcept`（测试专用，不属于 `CtRenderDevice`）。

### D5：GL 后端目标状态

每个 `CtRhiSurfaceId` 对应：

| 字段 | 说明 |
|------|------|
| `HWND hwnd` | 借来的窗口 |
| `HDC dc` | 该目标独占，`GetDC` 取得，注册失败/注销/析构时 `ReleaseDC` |
| `int pixelFormat` | 与辅助窗口格式兼容校验（RHI5 §3.3） |
| `int swapW/swapH` | 目标客户区尺寸，驱动 resize 语义 |

- `selectSurface(id)`：校验目标仍在册 → `wglMakeCurrent(dc, coreCtx)` → 记录 active；失败回滚到旧 current。
- `selectSurface(kNoSurfaceId)`：`wglMakeCurrent(helperDc, coreCtx)`，不释放任何目标 DC。
- `unregisterSurface(id)`：别名 0 先解析为真实 id；若它是活动目标，必须先 `selectSurface(kNoSurfaceId)`
  再 `ReleaseDC`；非活动目标直接 `ReleaseDC`，不改变 current。
- present program / quad、颜色目标、纹理、stream VAO/VBO 全部按设备共享，不随目标增加。
- 析构顺序：先释放所有目标 DC（当前目标先切回 helper DC）→ 删除 GL 对象 → context 最后销毁
  （保持 `ct_render_device_gl.h:13-15` 的成员顺序不变量）。

### D6：D3D11 后端目标状态

每个 id 对应一条 swap chain + 其 backbuffer texture（RHI3 用 `CopyResource` 从 color target 拷入，
不建 per-surface RTV）+ 尺寸；沿用 BITBLT / `DXGI_SWAP_EFFECT_DISCARD` 与经典 `Present()`。

- `selectSurface(id)` 只切换 active 指针与镜像 chain/backbuffer，不做上下文切换。
- `unregisterSurface(id)`：释放该目标的 backbuffer texture 与 chain；若它是活动目标，先切到 `kNoSurfaceId`。
- 同一 HWND 重复注册复用已有 id；禁止为同一 HWND 建第二条链。
- 析构时先释放所有 chain/backbuffer，再释放共享设备状态。

### D7：错误码与 trace

不新增 `CtRhiError` 枚举值，复用既有：

| 场景 | 错误码 |
|------|--------|
| 非法 HWND / 校验失败的重复句柄 / 未知 id | `kSurfaceNotAttached` |
| 超过 `kMaxSurfaces` | `kResourceLimit` |
| WGL/DXGI 创建、格式校验、current 切换失败 | `kSwapChainFailure` |
| present object 创建失败 / 客户区尺寸非法 | `kDeviceCreationFailed` / `kTargetSizeInvalid` |
| `enter()` 失败（未初始化/线程违约） | `kNotInitialized` |
| 旧后端使用非 primary 多目标 | `kUnsupportedOperation` |
| 无活动目标 blit/present | `kOk`（no-op，RHI4 契约） |

Trace 复用 `CtRhiPhase`，**不改变任何既有 aux 语义**：

| phase | aux0 | aux1 |
|-------|------|------|
| `kPresent` | `surfaceId`（legacy/离屏为 0） | blit error（既有语义） |
| `kPresentFailed` | `CtRhiError`（既有语义，必须保留） | `surfaceId` |
| `kSurfaceResized` | `surfaceId` | 保留既有尺寸编码 |

Legacy 后端 `activeSurface()` 默认返回 `kNoSurfaceId`；为了保持 RHI1-RHI5 的 trace 断言不变，
legacy/离屏 no-op 仍记录 `kPresent`，只是 `aux0 == 0`（与 primary 别名同值）。真实后端选择非主目标时
`aux0` 为真实 id，选择 primary 时仍为 0。

### D8：线程与生命周期

- 所有新增接口沿用设备创建线程亲和（debug abort / release 降级）：GL/D3D11 override 必须在入口调用
  `enter()`；基类默认实现不额外检查，而是委托给既有 `attachSurface()` / `detachSurface()` 承担亲和门禁。
- 调用方必须保证 HWND 在注销或设备析构前有效；RHI 内部不接管窗口销毁。
- 外部销毁窗口后 present 按 RHI5/3 现有规则返回 `kSwapChainFailure`，不调用失效 DC/chain。
- 失败回滚必须把 current（GL）或 active id（D3D11）恢复到调用前值。

---

## 5. 公开 API 汇总（本版新增）

| 位置 | 新增内容 | 兼容性 |
|------|----------|--------|
| `src/rhi/ct_render_device.h` | `CtRhiSurfaceId` / 两个常量 + 3 个非纯虚方法 + `activeSurface()` | 旧实现零改动 |
| `src/rhi/ct_render_device_factory.cpp` | 4 个基类默认实现 | 不 inline |
| `src/rhi/gl/ct_render_device_gl.h/.cpp` | 多目标表 + `selectSurface` / 注册/注销 + `uploadVerticesCallCountForTest()` / `registeredSurfaceCountForTest()` | 现有 RHI4/5 用例不变 |
| `src/rhi/d3d11/ct_render_device_d3d11.h/.cpp` | 多 chain 表 + 选择/注销 + 同样两个诊断钩子 | RHI3 经典 Present 不变 |
| `src/rhi/ct_rhi_trace.h` | 不改结构；`kPresent.aux0` / `kSurfaceResized.aux0` 记 surfaceId，`kPresentFailed.aux0` 保持 `CtRhiError` | 既有 trace 断言不变 |

---

## 6. 测试矩阵（不新增 ctest 目标）

扩展现有目标：`rhi_tests`（Null/Ref 契约）、`rhi_d3d11_tests`、
`rhi_gl_tests` / `rhi_gl_present_tests`（沿用 `CRISP_RHI_OPENGL` 宏隔离）。

| ID | 用例 | 判据 |
|----|------|------|
| W1 | 旧接口兼容 | `attachSurface` → `blit`/`present` 仍成功；`detachSurface` 回归 no-op |
| W2 | 双窗口共享 VB | 注册两目标 → 上传一次 → 各选一次 present；`uploadVerticesCallCountForTest()==1`；同命令流的 `readRenderTarget()` 与单目标基线逐像素一致 |
| W3 | 重复 HWND | 再次注册同一 HWND 返回同 id，且 `registeredSurfaceCountForTest()` 不变；注销一次后目标仍可用 |
| W4 | 活动目标切换 | `selectSurface(kNoSurfaceId)` → blit/present no-op（仍记录 `kPresent`，aux0=0）；再选回目标恢复 present |
| W5 | resize 隔离 | 改目标 A 尺寸不影响 B；旧尺寸 target blit → `kResourceLimit`（RHI5 P3 语义） |
| W6 | 注销与析构 | 注销活动/非活动目标；设备析构后目标计数归零，`liveDeviceCountForTest()==0`（GL） |
| W7 | 失败注入 | 超限 → `kResourceLimit`；非法 HWND → `kSurfaceNotAttached`；失败时 `outId == kNoSurfaceId`；错误后已注册目标仍可用（RHI5 P3/P6 继续覆盖尺寸/格式/present object 失败路径） |
| W8 | 旧后端 | Null/Ref 对非 primary id 返回 `kUnsupportedOperation`，不崩溃 |
| W9 | 跨后端（可选） | 双方可用时，各自在双窗口注册状态下用 `readRenderTarget()` 对同一命令流做 G1 逐像素比对；present 成功即止，不直接比较窗口 backbuffer |

GL present 的 `1-v` 镜像方向继续由 doc13 P4 的默认帧缓冲 `glReadPixels` 用例覆盖，本版不重复判据。

性能判据沿用“结构计数 + 中位墙钟仅打印”：双窗口场景的 `uploadVertices` 调用数不随窗口数增长，
墙钟只输出不设阈值。

---

## 7. 风险与缓解

| 风险 | 影响 | 缓解 |
|------|------|------|
| DXGI 一窗口多链崩溃 | D3D11 测试红 | 重复 HWND 复用 id；链创建前先查表 |
| GL current DC 与 active 不一致 | present 画错窗口/黑屏 | `selectSurface` 成功才提交；失败回滚旧 current |
| 注销活动目标后悬挂指针 | 崩溃 | 先切 `kNoSurfaceId` 再释放目标资源 |
| 窗口外部销毁 | 失效 HWND 上操作 | 每帧 `IsWindow` 检查；返回 `kSwapChainFailure` |
| 多目标放大内存预算 | 32 位地址空间 | `kMaxSurfaces=4`；一设备一 VB；禁止 per-surface 几何缓存 |
| 与 RHI-D14 冲突 | present 语义漂移 | 不新增 present 方法，`present()` 仍是唯一出口 |

---

## 8. 施工清单

| 阶段 | 文件 | 内容 |
|------|------|------|
| A1 | `src/rhi/ct_render_device.h` | 新增 id 类型/常量与 4 个非纯虚声明（含 `activeSurface()`） |
| A2 | `src/rhi/ct_render_device_factory.cpp` | 基类默认实现（legacy 映射） |
| A3 | `src/rhi/gl/*` | 多目标表、注册/注销/选择、DC 生命周期、上传计数钩子 |
| A4 | `src/rhi/d3d11/*` | 多 chain 表、注册/注销/选择、上传计数钩子 |
| A5 | `tests/rhi/*` | W1-W8 用例；W9 跨后端可选未启用；不改 `add_test` 数量 |
| A6 | `docs/status.md` / `README.md` | 回写 RHI6 `DEPLOYED_OK` 与测试计数 |

流程：**架构审查 rev.1 → 编码 → 代码审计（MUST/WARN 全闭合）→ 代码审查 PASS → 测试稳定性 → 文档回写**。

---

## 9. 验收与收尾

1. 架构审查 rev.1 PASS；代码审计 REJECT 后 MUST/WARN 全闭合，复审 PASS，代码审查最终 PASS。
2. 全量构建 + `ctest` **18/18** 全绿；新增 W1-W8 全绿，W9 跨后端用例延后。
3. 连续 3 次全量 `ctest` 稳定性验证全绿（18/18）。
4. `rhi_tests` 60、`rhi_d3d11_tests` 8、`rhi_gl_present_tests` 10。
5. 回写 `docs/status.md`、`README.md`、`docs/ui/11` §13 开放问题 7 裁决为 RHI6。

---

DEPLOYED_OK
