# RHI5：OpenGL 窗口 present（架构规范）

> 版本：**rev.6**（rev.0 REJECT→rev.1 闭合 B1-B5；rev.1 REJECT→rev.2 闭合
> BLOCK-1/2/3；rev.2 终审 REJECT→rev.3 闭合 B-NEW-1，见 §13；rev.4 为 RHI7
> sRGB present 镜像回写；rev.5 为 B 阶段平台句柄与 Linux 降级回写，见 §15；
> rev.6 提出并完成 A 阶段 Linux X11/EGL 窗口 present 架构，见 §16–§17）。
> 状态：A 阶段架构审查 PASS、实现/审计/审查 PASS，`DEPLOYED_OK`；远端证据见 §17。
> 定位：`docs/ui/11` 把 RHI5 登记为“可选”且验收列为 `—`；本文件首次为
> **GL 窗口 present** 给出可验收的边界。RHI5 其它候选（MSAA / D3D12 /
> Vulkan）**明确不在范围**，见 §1.2。

---

## 1. 目标与范围

### 1.1 本规范交付物（in scope）

把 RHI4 的 OpenGL 3.3 core **离屏**设备扩展为“可把离屏颜色目标呈到真实
窗口”的设备，补齐 present 能力（与 RHI3 D3D11 的 present **能力对等**，但
实现机制不同——见下方适用性限制）：

1. `attachSurface(hwnd)` 接受借来的原生窗口句柄，创建 WGL 交换设施；
2. `blitColorTargetToBackbuffer()` 把离屏 FBO 的颜色目标送到默认帧缓冲；
3. `present()` 调用 `SwapBuffers`，把后台缓冲呈到屏幕；
4. 解决 RHI4-D13 登记的 **整幅垂直镜像**问题（§3）；
5. 新增独立测试目标 `rhi_gl_present_tests`，真实窗口冒烟 + 屏幕像素校验。

**适用性限制（rev.1 审查 BLOCK-3）**：WGL 要求目标 HDC 的像素格式与创建
core context 时使用的格式兼容（§3.3）。因此本方案**仅支持 attach 前无预设
像素格式、或格式与 RHI4 PFD 兼容的窗口**。审查核查确认：当前
`CtPlatformWindowWin32`（src/ui/platform/ct_platform_window_win32.cpp:53）
与 D3D11 测试窗口都只 `CreateWindowExW`、不设像素格式（`GetPixelFormat==0`），
走 §3.3"无格式→设相同 PFD"分支，present 可用；因此该限制在**当前代码库成立**。
未来若接入预设格式的窗口（如 Qt `QOpenGLWidget` 带深度缓冲），present 会
直接返回 `kSwapChainFailure`——届时需另立规范（第二 context / 独立离屏窗口
+ 屏幕 quad），不在本版范围。D3D11 的 DXGI 链对任意 HWND 自管格式，这点与
GL 方案**不等价**，不应表述为"实现对齐"。

### 1.2 不在范围（out of scope）

| 候选 | 延后理由 |
|------|----------|
| MSAA | 与 G1“逐像素一致”冲突（doc11 §1.2 / doc12 E5），采样数恒 1；`CtRhiFeature::kMsaa` 仍返回 false |
| sRGB framebuffer（硬件 attachment） | **RHI7 已以 additive format 落地**（docs/ui/15 `DEPLOYED_OK`）：`GL_RGBA8` + CPU 编码，不启用硬件 sRGB；present shader 仍只做 1-v 镜像，无 gamma，T5 已验证镜像不变 |
| D3D12 / Vulkan | 全新后端，需要独立的设备抽象扩展，不在“窗口 present”范畴 |
| 多窗口 / 共享顶点缓冲 | RHI6 已落地：一设备多目标 + 共享 VB（docs/ui/14，`DEPLOYED_OK`） |

本规范**不修改任何既有虚方法签名**（R4-G2），不改变 RHI4 的离屏读回语义。

---

## 2. 设计原则（继承 AGENTS.md + doc12）

1. **类型安全第一**：复用 `CtRhiError` 现有错误码，不新增枚举值（除非 §5.3 证明必要）。
2. **所有权明确**：RHI 只借 HWND（D3D11 doc §6 契约）；RHI 拥有 WGL 上下文与 Present 专用的 GL 对象；窗口由 UI3/调用方拥有。
3. **失败零残留**：`attachSurface` 先建后提交，失败回滚（对齐 D3D11 audit MUST-2 的教训）。
4. **热路径零堆分配**：present 帧路径不得 `new`；资源在创建期分配、容量保留。
5. **线程规则显式**：所有入口沿用 `CtRenderDeviceGl::enter()` 的线程亲和 + 当前上下文检查。
6. **离屏语义不变**：未 attach 窗口时，`blit`/`present` 仍是成功的 no-op（RHI4 契约）。

---

## 3. 关键技术决策：镜像处理（RHI4-D13 的闭环）

### 3.1 问题

RHI4 的投影取 `ndc.y = 2y/h - 1`（doc12 §6.1 写法 B），使 `glScissor` 与
`glReadPixels` 的行序与 UI 一致。代价是：**UI 顶部画在 GL 窗口坐标底部**
（整幅垂直镜像）。离屏读回时 `glReadPixels` 自下而上枚举恰好抵消了该镜像；
一旦呈到真实窗口，抵消消失，屏幕内容会上下颠倒。

### 3.2 决策：Present 专用 shader 做一次 Y 翻转

**不**改 RHI4 的投影（那会破坏 24 个已通过的用例与 scissor 语义），**不**用
`glBlitFramebuffer`（无翻转语义且 core profile 下 FBO→默认缓冲的 blit 在
部分驱动上受限）。新增一条 **present-only program**：

present program 是一条**独立** program，由专用 VS + FS 组成（不复用
`kTexturedVertexShader` 的 uniform 状态——每个 program 的 uniform 独立，
见 rev.0 审查 B2）。quad 顶点使用**归一化坐标** `aPos ∈ {(0,0),(1,1)}`、
`aUv ∈ {(0,0),(1,1)}`（左下↔UV 原点），VBO 在 attach 时创建一次、**resize
后无需重建**（rev.1 审查 BLOCK-1：`viewportSize` 若随 swapW/H 变而顶点是旧的
像素坐标会导致 quad 不满屏；归一化顶点彻底消除这条耦合）：

```glsl
// kPresentVertexShader (quad 顶点已是 0..1 归一化坐标)
#version 330 core
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
// loc 2 (aColor) 省略：VS 不使用它，未 enable 的属性数组取常量值（审查建议 4）
out vec2 vUv;
void main() {
  gl_Position = vec4(2.0*aPos.x - 1.0, 2.0*aPos.y - 1.0, 0.0, 1.0);
  vUv = aUv;
}

// kPresentFragmentShader
#version 330 core
in vec2 vUv;
uniform sampler2D src;
out vec4 outColor;
void main() { outColor = texture(src, vec2(vUv.x, 1.0 - vUv.y)); }
```

**不再有 `viewportSize` uniform**（§4.1 的 `presentViewportLoc` 字段删除），
也无需每次 blit 重设——quad 永远是归一化满屏。屏幕顶部 NDC y=1 → `vUv.y=1`
→ 采样 `v=0` → FBO 的 UI 顶部；屏幕底 → `vUv.y=0` → 采样 `v=1` → UI 底部。
**`1-v` 方向经审查数学推导确认正确，禁止改成 `v`**。

**uniform 初始化清单**（attach 创建 program 后立即执行，仅需 sampler）：
1. `glUseProgram(presentProgram)`；
2. `glActiveTexture(GL_TEXTURE0)` + `glUniform1i(presentTexLoc, 0)`（doc12 §6.3 sampler 必须为 unit 0）。

该 program **只在 present 路径使用**，不进入 solid/textured 两条既有路径。
present quad 的 VBO 只含 `aPos(2f)+aUv(2f)`，stride = 16 字节（审查建议 4）。

### 3.3 同 context 切换 drawable（不引入第二 context）

WGL 的 `wglShareLists` / `wglCreateContextAttribsARB(share)` 在 MinGW + 多
驱动下语义脆弱，因此 **不引入第二 context**——但**同一个 context 必须把它的
drawable 从辅助窗口切到目标窗口**，否则默认帧缓冲属于辅助窗口，present 会
画到 16×16 隐藏窗口而目标窗口从未被写入（rev.0 审查 B1）。

RHI4 的 core context 建在 16×16 辅助窗口 DC（doc12 §3.4）：
- `m_ctx` 持有 `helperDc` 与 core HGLRC；
- 离屏渲染全程 FBO，drawable 是辅助窗口（关闭/隐藏，仅作 GL 承载）；
- WGL 规则：**同一个 HGLRC 可以用 `wglMakeCurrent` 绑定到任意“像素格式与
 创建时一致”的 HDC**（MSDN：`wglMakeCurrent` 要求新 DC 的 pixel format 与
 context 创建时的 format 兼容）。

因此 present 序列（在 §5.1 attach 时建立、§5.2/§5.3 使用）：

1. attach 时对目标 HWND `GetDC` → `GetPixelFormat(hdc)`：
   - 若目标窗口已有像素格式且与 core context 的 format **不同** → 无法用本
     context 直接呈递，返回 `kSwapChainFailure`（RHI5-D7）；不强行 `SetPixelFormat`
     覆盖 UI3/Qt 已设的格式（每窗口只能设一次，doc12 §3.4 陷阱 1）。
   - 若无格式（`GetPixelFormat == 0`）→ 取 `GetPixelFormat(helperDc)` 的**索引**
     直接 `SetPixelFormat(presentDc, helperFormat, &pfd)`（审查建议：多 ICD 系统上
     对目标 DC 重新 `ChoosePixelFormat` 可能返回不同索引导致 `wglMakeCurrent` 匹配
     失败；用 helper 的确切索引保证兼容）；失败 → `kSwapChainFailure`。
2. `wglMakeCurrent(presentDc, coreCtx)` 把 core context 切到目标窗口 DC；
   失败 → 回滚 `wglMakeCurrent(helperDc, coreCtx)` + `ReleaseDC`，返回 `kSwapChainFailure`。
3. present 完成时**保持** current 在 presentDc（下一帧 blit/present 复用），
   `detachSurface` 与析构时才切回 helperDc（§5.5 / §9，rev.0 审查 B3）。

> `SwapBuffers` 由 `gdi32.dll` 导出（现有链接已含 gdi32），不是 GL 扩展，
> 无需加入 doc12 §4.2 的 loader 入口清单。

---

## 4. 架构与状态

### 4.1 新增状态（放进 `CtRenderDeviceGl::Impl`）

| 字段 | 类型 | 用途 |
|------|------|------|
| `presentHwnd` | `HWND` | 借来的窗口（nullptr = 离屏模式） |
| `presentDc` | `HDC` | 从 HWND 取得的 DC（present 用它 SwapBuffers） |
| `presentPixelFormat` | `int` | 目标 DC 的像素格式，用于兼容校验（§3.3） |
| `presentProgram` | `GLuint` | §3.2 的翻转 program |
| `presentTexLoc` | `GLint` | `src` sampler uniform 位置 |
| `presentVao` / `presentVbo` | `GLuint` | 归一化全屏 quad（0..1）专用，独立于 stream VAO/VBO；resize 不重建（rev.1 审查 BLOCK-1） |
| `swapW` / `swapH` | `int` | 后台缓冲尺寸（取客户区真实尺寸） |

`helperDc`（辅助窗口 DC）由 `CtGlContext::dc()` 提供（已存在，无需新增字段）。
**HDC 生命周期（rev.0 审查 B3，三处必须配对）**：
- attach 失败：每个失败分支 `ReleaseDC(presentDc)`（§5.1）；
- 重复 attach（已绑定→新 HWND）：提交新 DC 前先 `ReleaseDC(旧 presentDc)`；
- detach 与析构：先 `wglMakeCurrent(helperDc, core)` 切回，再 `ReleaseDC(presentDc)`；
  `CtGlContext` 的 RAII 析构只释放 helperDc，**不覆盖借来的 presentDc**（§9）。

GL 对象（presentProgram/VAO/VBO）在 `create()` 成功后**惰性创建**于
`attachSurface()`，`detachSurface()` 保留（容量复用），析构时随 device 删除
（此时 core context 仍 current，见 §9）。

### 4.2 状态机

```
        (off-screen)  attach(hwnd)成功
   O -----------------------------> P (present)
       <-----------------------------
         detach() 或 attach 失败回滚
```

- `O`（离屏）：`presentHwnd == nullptr`，`present()`/`blit()` 返回 `kOk` no-op。
- `P`（窗口绑定）：`presentHwnd != nullptr`，`present()` 执行 SwapBuffers。

状态转换只在 `attachSurface`/`detachSurface` 发生，且必须 `enter()` 成功。

---

## 5. 方法契约（逐方法）

### 5.1 `attachSurface(h.native)`

1. `enter()`（线程亲和 + 当前 context），失败 → `kNotInitialized`；
2. `h.native == nullptr` → `kSurfaceNotAttached`；
3. `static_cast<HWND>` 后 `IsWindow` 失败 → `kSurfaceNotAttached`；
4. `GetDC(hwnd)` + `GetClientRect` 取客户区，宽或高 ≤0 → `kTargetSizeInvalid`（先 `ReleaseDC`）；
5. **像素格式兼容校验（§3.3，rev.0 审查 B1）**：`GetPixelFormat(presentDc)`；
   - 已有格式且与 core context format 不同 → `kSwapChainFailure` + `ReleaseDC`；
   - 无格式 → 用与辅助窗口相同的显式 PFD `SetPixelFormat`，失败 → `kSwapChainFailure` + `ReleaseDC`；
6. 惰性创建 present program / quad + 设 §3.2 uniform 清单（§4.1），失败 → `kDeviceCreationFailed`，`ReleaseDC`；
7. `wglMakeCurrent(presentDc, coreCtx)`，失败 → 回滚 `wglMakeCurrent(helperDc, coreCtx)` + `ReleaseDC` → `kSwapChainFailure`；
8. **先全部成功再提交**：暂存旧 `presentHwnd/presentDc/presentPixelFormat/swapW/swapH`，若旧 `presentDc` 非空先 `ReleaseDC(旧)`，再提交新值（rev.0 审查 B3 重复 attach 泄漏）；
9. 返回 `kOk`。步骤 2–7 任一失败都 `ReleaseDC` 且保持步骤 8 之前的状态。

> 与 D3D11 的差异：GL 不创建 swap chain 对象（WGL 交换设施即 HDC + 默认帧
> 缓冲），故不需要 `recreateSwapChain()`；“先建后提交”的原子性由步骤 8 保证。
> 像素格式校验是 GL 特有负担（D3D11 的 DXGI 链自行管理格式）。

### 5.2 `blitColorTargetToBackbuffer(dirtyHint)`

1. `enter()`；记录 `presentDirty`（供调试，不参与复制）；
2. 未绑定窗口 → `kOk` no-op；
3. `IsWindow(presentHwnd)` 失败（外部销毁窗口）→ `kSwapChainFailure`（rev.0 审查建议 4/5；不要在其上调用 SwapBuffers）；
4. `lastTarget` 为空 → `kResourceLimit`；
5. 目标尺寸与 `swapW/swapH` 不符 → `kTargetSizeInvalid`（对齐 D3D11）；
6. 把默认帧缓冲设为渲染目标（`glBindFramebuffer(FRAMEBUFFER, 0)`），
   `glViewport(0,0,swapW,swapH)`（viewport 仍随窗口尺寸，但 quad 是归一化的，
   不需要更新 VBO）；`glUseProgram(presentProgram)` +
   `glActiveTexture(GL_TEXTURE0)` + 绑定 `lastTarget` 纹理 +
   `glUniform1i(presentTexLoc, 0)`（§3.2 清单，rev.0 审查 B2 / rev.1 BLOCK-1）；
7. **保持 `GL_SCISSOR_TEST` 常开**（doc12 §6.3 设备创建期 enable 一次，
   `beginFrame` 不会重新 enable；rev.0 审查 B5）：`glScissor(0,0,swapW,swapH)`
   覆盖全屏，dirtyHint 仅提示，不 disable scissor/blend；
8. 画全屏 quad（`1-v` 翻转，§3.2）；
9. 把渲染目标恢复为 FBO 0（即 `endFrame()` 后的基线状态；不恢复离屏 FBO——
   `readRenderTarget` 自己会重新 bind，审查建议 1）；
10. `debugLayer` 时查一次 `glGetError`。

### 5.3 `present()`

1. `enter()`；未绑定窗口 → `kOk` no-op；
2. `IsWindow(presentHwnd)` 失败 → `kSwapChainFailure`（不再在失效 DC 上 SwapBuffers）；
3. `SwapBuffers(presentDc)`，失败 → `kSwapChainFailure`；
4. 成功后清 `presentDirtyValid`（对齐 D3D11）；
5. 不改离屏 target/读回缓冲。

### 5.4 `resizeTarget(w,h)`

- 已绑定窗口：**忽略调用方尺寸**，用 `GetClientRect` 的真实客户区更新
  `swapW/swapH`（客户区权威，对齐 D3D11），`GetClientRect` 失败 → `kTargetSizeInvalid`；
- 未绑定窗口：沿用 RHI4 原语义（更新离屏尺寸，保留读回容量）；
- **两个分支都清 `lastTarget`**（对齐 RHI4 ct_render_device_gl.cpp:383 与 D3D11:577）：
  调用方 resize 后必须重建 target 并重新 `beginFrame` 才能 blit，否则 `kResourceLimit`。

### 5.5 `detachSurface()`

- `enter()` 失败则静默返回（void 契约）；
- **先 `wglMakeCurrent(helperDc, core)` 切回辅助 DC**（rev.0 审查 B1/B3），
  再 `ReleaseDC(presentDc)`（若 `IsWindow(presentHwnd)` 为假，跳过 SwapBuffers
  但仍需释放 DC——审查建议 1）；
- 清 `presentHwnd/presentDc/presentPixelFormat/swapW/swapH`，清 `lastTarget/inFrame`；
- present program / quad **保留**（可重绑，零重分配）；
- 离屏 FBO 与 stream VAO/VBO 不受影响。

---

## 6. 错误通道与诊断

| 场景 | 错误码 |
|------|--------|
| `enter()` 失败（线程亲和/无 context） | `kNotInitialized`（所有入口统一） |
| 空/非法 HWND | `kSurfaceNotAttached` |
| 客户区尺寸非法 | `kTargetSizeInvalid` |
| 像素格式不兼容 / `wglMakeCurrent` 失败 / `SwapBuffers` 失败 / 窗口外部销毁 | `kSwapChainFailure` |
| present program / quad 创建失败 | `kDeviceCreationFailed` |
| lastTarget 为空时 blit | `kResourceLimit` |
| 未绑定窗口时 blit/present | `kOk`（no-op） |

不新增枚举值（§2.1）：现有 `kOk..kUnsupportedOperation`（0–10，共 11 个，
审查建议 3）足够表达所有失败场景。`lastGlErrorForTest()` 在 present 路径照常
记录原始 GL 枚举。

---

## 7. 测试策略（RHI5 验收判据）

新增独立目标 `rhi_gl_present_tests`（宏隔离 + `SKIP_RETURN_CODE 77` + 独立
入口 `gl_present_main.cpp` 探针），遵循 doc12 R4-G2 的教训：**宏只加在该目标**。

| 用例 | 判据 |
|------|------|
| P1 离屏 no-op | 未 attach 时 blit/present 均 `kOk` |
| P2 非法 handle | `nullptr` 与 `0x1234` → `kSurfaceNotAttached` |
| P3 真窗口生命周期 | 建隐藏测试窗口 → attach → 画帧 → blit → present#1 → 改窗口大小 → resizeTarget → **旧 target blit → `kResourceLimit`**（§5.4）→ 新 target → present#2 → detach → 回归 no-op |
| P4 镜像方向 | 画“顶部红、底部蓝”→ blit（当前 current 在 presentDc）→ **默认帧缓冲 `glReadPixels`** 读回：读回 row0（GL window y=0，屏幕底部）应为蓝、最后一行（屏幕顶部）应为红（**专测 §3 的 `1-v` 翻转**） |
| P5 尺寸不符 | target 与 swapW/H 不符 → `kTargetSizeInvalid` |
| P6 失败零残留 | attach 失败后仍可离屏 render + readback（无残留 DC / 无残留 current 阻塞） |

窗口建立沿用 D3D11 测试的 `createHiddenTestWindow` 模式（独立窗口类、
`ShowWindow(SW_SHOWNOACTIVATE)`、`GetClientRect` 取真实尺寸）。

**像素校验走 GL 自身而非 GDI `GetPixel`**（rev.0 审查 B4）：加速 WGL 窗口的
前台缓冲由驱动管理，GDI `GetPixel` 对有 pixel format 的 DC 典型返回陈旧值、
黑色或 `CLR_INVALID`，不可作硬判据。P4 在 blit 之后、`SwapBuffers` 之前对
**默认帧缓冲** `glReadPixels` 读回（此时 current 在 presentDc，drawable 是
目标窗口），天然测到 `1-v`。GDI `GetPixel` 仅可作辅助参考。

**运行时 skip 机制**（rev.0 B4 + rev.1 BLOCK-2 修订）：

- **实现路径**：`CtTestRegistry`（tests/event/test_harness.h）只有
  `g_assertFailures` + `runAll()`，**无用例级 skip**。不改 harness：测试文件
  维护文件级 `static bool s_headless = false`，并导出一个访问函数
  `bool headlessSkipped() noexcept`（在测试目录共享头 `rhi_present_skip.h` 中
  声明，`test_rhi_gl_present.cpp` 定义，`gl_present_main.cpp` 调用）。**不得**让
  `gl_present_main.cpp` 直接读 `static` 变量——那是内部链接，跨 TU 不可见
  （rev.2 终审 B-NEW-1）。需要窗口的用例在**确定性环境判据**成立时置位并
  `return`（不增加 `g_assertFailures`）。
- **skip 判据仅限环境性条件**（不得用运行期 `kSwapChainFailure`——那会掩盖
  attach 顺序/回滚/镜像等真实实现 bug，使 RHI5 "测试通过却从未真正 present"）：
  ① 启动 GL 设备探针失败；② `RegisterClassExW` / `CreateWindowExW` 失败
  （无交互桌面）。这两类与 D3D11 测试的 skip 判据一致（test_rhi_d3d11.cpp:203）。
- **入口汇总顺序**（rev.1 BLOCK-2 + rev.2 终审 B-NEW-1：skip 优先会掩盖红测，
  且不得引入第二个模糊状态）：`gl_present_main.cpp` 先 `failures = runAll()`；
  **若 `failures > 0` → return 1（失败优先）**；
  否则若 `headlessSkipped()` 为真 → return 77（SKIP）；否则 return 0。
  `headlessSkipped()` 本身即表示"有窗口用例因环境跳过"，无需另设标志。
- present 返回的 `kSwapChainFailure` 一律按真实失败计入断言（环境已在建窗阶段
  判定），不转 SKIP。

---

## 8. 风险与缓解

| 风险 | 缓解 |
|------|------|
| `SwapBuffers` 在无桌面 CI 崩溃 | 探针检测 + 独立窗口显示失败则 skip 77；不静默吞错误 |
| 默认帧缓冲格式/位深差异 | present 只做纹理采样复制，不依赖格式；NEAREST + 无 MSAA |
| 镜像翻转错误（P4 失败） | 专测 P4 抓方向；不改 RHI4 投影（24 用例回归保护） |
| present quad 污染离屏状态 | 每次 blit 后恢复 FBO 0；present VAO/VBO 独立于 stream；**保持 `GL_SCISSOR_TEST` 常开**（rev.0 审查 B5，不 disable 破坏 damage 语义） |
| 新 program sampler 未初始化导致黑屏 | attach 后设 sampler unit 0（§3.2 清单，rev.0 审查 B2）；`glViewport` 在每次 blit 设（§5.2 步骤 6） |
| 窗口被外部销毁 | `IsWindow(presentHwnd)` 校验 → `kSwapChainFailure`；析构/detach 切回 helperDc 再 ReleaseDC |
| I1 同线程单设备 | present 测试遵守（每个用例一个 GL 设备；探针设备作用域内析构） |

---

## 9. 实施顺序

1. `src/rhi/gl/ct_gl_shaders.h` 加 `kPresentVertexShader` + `kPresentFragmentShader`（§3.2 完整 VS+FS，quad 归一化坐标）；
2. `ct_render_device_gl.h/.cpp` 的 `Impl` 加 §4.1 字段（含 `presentPixelFormat`；无 viewportLoc），实现 §5 五个方法；
3. `CtRenderDeviceGl::create()` 中**不**创建 present 对象（惰性于 attach）；
4. 析构：先 `wglMakeCurrent(helperDc, core)` + `ReleaseDC(presentDc)`（若绑定），
   再 `destroyGlObjects()` 加删 present program/VAO/VBO（rev.0 审查 B3）；
5. `tests/rhi/rhi_present_skip.h`（`headlessSkipped()` 声明）+ `test_rhi_gl_present.cpp`
   （定义 + 文件级 s_headless）+ `gl_present_main.cpp`（调用，failures 优先汇总）+ CMake 目标（§7）；
6. 审计 → 修复 → 审查 → 修复 → 测试 → 文档回写 `DEPLOYED_OK`。

---

## 10. 决策登记（供审查打回）

| 编号 | 决策 | 理由 |
|------|------|------|
| RHI5-D1 | 不改 RHI4 投影，present shader 做 `1-v` 翻转 | 保护 24 个已通过用例与 scissor 语义 |
| RHI5-D2 | 不引入第二 WGL context / 不共享对象 | 同 context 内即可完成，避免 share group 脆弱性 |
| RHI5-D3 | 不用 `glBlitFramebuffer` | 无翻转语义；FBO→默认缓冲 blit 在部分驱动受限 |
| RHI5-D4 | present 对象惰性创建于 attach、detach 保留 | 离屏用例零开销；重绑零重分配 |
| RHI5-D5 | 不新增错误码 | 现有 11 个码（0–10）足够表达所有失败场景 |
| RHI5-D6 | 客户区尺寸权威（同 D3D11） | OS 可能调整窗口，调用方尺寸不可信 |
| RHI5-D7 | 目标 HWND 像素格式兼容校验 + `wglMakeCurrent` 切换与回滚 | 同 context 必须切 drawable 到目标窗口，否则画到辅助窗口（审查 B1） |
| RHI5-D8 | present 独立 program（完整 VS+FS，quad **归一化坐标**，无 viewportSize uniform）+ sampler 初始化；`1-v` 方向不得改号 | 新 program 的 uniform 独立，不初始化会黑屏（审查 B2）；归一化坐标消除 resize 后 VBO 与 viewport 不一致（审查 BLOCK-1）；翻转方向经推导确认 |
| RHI5-D9 | HDC 三处配对：attach 失败 / 重绑旧 DC / 析构与 detach 切回 helperDc | 防止 DC 泄漏与残留 current 阻塞窗口销毁（审查 B3） |
| RHI5-D10 | P4 改用默认帧缓冲 `glReadPixels`（非 GDI GetPixel）+ 运行时 skip 汇总 | GDI 读加速缓冲不可靠；GL 创建成功 ≠ 有可交换桌面（审查 B4） |
| RHI5-D11 | present 路径保持 `GL_SCISSOR_TEST` 常开，`glScissor(0,0,swapW,swapH)` | 不 disable，否则破坏 RHI4 damage 局部更新语义（审查 B5） |

---

## 11. rev.0 架构审查闭合表（首轮 REJECT → rev.1）

| 编号 | 阻塞问题（rev.0） | rev.1 闭合位置 |
|------|-------------------|----------------|
| B1 | present 画到辅助窗口（无 `wglMakeCurrent`/像素格式校验） | §3.3 + §5.1 步骤 5/7 + D7（像素格式兼容/wglMakeCurrent/回滚） |
| B2 | present program 的 viewport/sampler uniform 缺失 → 黑屏 | §3.2 完整 VS+FS + sampler 初始化 + §5.2 步骤 6 + D8（rev.2 进一步改归一化 quad，删除 viewportLoc） |
| B3 | HDC 在析构与重复 attach 路径遗漏 ReleaseDC | §4.1 HDC 三处配对 + §5.1 步骤 8 + §5.5 + §9 步骤 4 + D9 |
| B4 | P4 用 GDI GetPixel 不可行 + 无运行时 skip | §7 P4 改 glReadPixels + 运行时 skip 汇总 + D10 |
| B5 | `glScissor` 关闭破坏 RHI4 常开基线 | §5.2 步骤 7 保持 enable + §8 风险表 + D11 |

非阻塞建议闭合：步骤 7 恢复 FBO 0（§5.2）、resize 清 lastTarget 与调用方重建义务
（§5.4）、错误码 11 个（§6）、`IsWindow` 统一校验（§5.2/§5.3）、P3 补 kResourceLimit
断言（§7）、完整 VS+FS 写出（§3.2）。

> 注：审查对 §3 的 `1-v` 翻转方向给出**数学推导 PASS**（屏幕顶 v=1→采样 FBO
> v=0→UI 顶部；屏幕底 v=0→采样 FBO v=1→UI 底部）。rev.1/rev.2 保留该方向不变。

---

## 12. rev.1 架构审查闭合表（第二轮 REJECT → rev.2）

| 编号 | 阻塞问题（rev.1） | rev.2 闭合位置 |
|------|-------------------|----------------|
| BLOCK-1 | present quad 用像素坐标，resize 后 VBO 未重建 → present#2 尺寸错误 | §3.2 改**归一化 quad**（aPos 0..1，VS 无 viewportSize 除法）+ §4.1 删 presentViewportLoc + §5.2 步骤 6 + D8 |
| BLOCK-2 | skip 判据含运行期 kSwapChainFailure（掩盖真实 bug）+ 汇总顺序 skip 优先（掩盖红测）+ harness 无 skip 支持 | §7 重写：判据仅限设备探针/建窗失败，failures 优先 return 1，文件级 static bool 实现路径，present 失败按真实失败计入 |
| BLOCK-3 | 缺窗口 pixel format 适用性限制；"与 D3D11 对齐"表述失实 | §1.1 补适用性限制 + 当前 UI3 满足前提的核查证据 + 修正为"能力对等、机制不同" |

**审查对首轮 B1 担忧的核查结论（避免重复争议）**：审查方独立核查确认——用户
担忧的"UI3/Qt 窗口 pixel format 不兼容导致 present 几乎总失败"在**当前代码库
不成立**：`CtPlatformWindowWin32`（src/ui/platform/ct_platform_window_win32.cpp:53）
与 D3D11 测试窗口都只 `CreateWindowExW`、不设像素格式（`GetPixelFormat==0`），
走 §3.3"无格式→设 helper 索引"分支，present 可用。BLOCK-3 的要求仅是**登记
该前提**，不是推翻方案。rev.2 已在 §1.1 显式写明，并采纳审查建议用
`GetPixelFormat(helperDc)` 的确切索引（§3.3 步骤 1）。

非阻塞建议闭合：detach/析构 ReleaseDC 前 IsWindow 校验（§5.5/§9）、
`ensureCurrent` 只比 context 句柄故 attach 后离屏 draw 安全无需切回（§3.3
第 3 点说明）、离屏 draw 每 cmd 重设 scissor 不污染（§5.2 步骤 7）、
present quad 顶点布局 stride 16 字节（§3.2）。

> rev.2 已闭合两轮架构审查的全部 8 项 blocking（rev.0: B1-B5；rev.1: BLOCK-1/2/3）。

---

## 13. rev.2 终审闭合表（第三轮 REJECT → rev.3 最终）

| 编号 | 阻塞问题（rev.2 终审） | rev.3 闭合位置 |
|------|-------------------|----------------|
| B-NEW-1 | `static bool s_headless` 是文件级内部链接，跨 TU 不可见；"至少一个用例跳过"附加状态未定义 | §7 定义 `headlessSkipped()` 导出函数（`rhi_present_skip.h` 声明 / 测试文件定义 / `gl_present_main.cpp` 调用），汇总只用该函数单一状态；§9 步骤 5 同步文件清单 |

终审同时确认（无需改动）：`1-v` 翻转方向数学正确；P4 判据"row0 蓝、最后一行红"与
翻转推演一致（且与 doc12 离屏测试 5 的方向相反是正确的——一个经 present 翻转、
一个不经过）；BLOCK-1（归一化 quad）与 BLOCK-3（适用性限制）闭合成立；
D1-D11 与全文字段/错误码无残留矛盾。

终审非阻塞建议吸收：§8 去掉已删除的 viewport uniform 残留、§6 补
`kNotInitialized`、§5.5/§9 补 IsWindow 校验说明（见各节修订）。

> **rev.3 已闭合三轮架构审查全部 9 项 blocking（B1-B5 / BLOCK-1/2/3 / B-NEW-1）。**
> 规范达到可实施状态，进入编码阶段（§9）。

---

## 14. 实现验收（DEPLOYED_OK）

- **架构审查**：rev.0/rev.1/rev.2 三轮 REJECT 共 9 项 blocking，rev.3 **PASS**。
- **代码审计**：CONDITIONAL → 4 WARN（skip 判据收窄、部分构造回滚、重复 attach
  回滚到 oldDc、类注释更新）+ 4 SUGGEST 全部修复。
- **代码审查**：**PASS**，与 rev.3 逐条一致；1 项非阻塞措辞张力（§5.5 正文要求
  "IsWindow 假仍 ReleaseDC" vs §12 非阻塞建议"ReleaseDC 前 IsWindow 校验"）——
  实现采纳 §12 的 IsWindow 校验（窗口外部销毁时系统已回收其 DC，无资源泄漏），
  §5.5 措辞以此为准。
- **测试**：新增独立目标 `rhi_gl_present_tests`（6 用例 P1-P6），真实窗口 + 默认
  帧缓冲 `glReadPixels` 的 P4 镜像方向校验通过；全量 ctest **18/18**（5 次稳定性
  验证全绿），RHI4 的 24 用例无回归。
- **状态**：**RHI5（GL 窗口 present）`DEPLOYED_OK`**。MSAA / D3D12 / Vulkan 仍
  不在范围（§1.2）。规范内两处纯描述性残留（presentDirty 调试态未实现、
  GetDC/GetClientRect 顺序更安全）在文档回写时向实现对齐，不影响验收。

---

## 15. rev.5：B 阶段平台句柄与 Linux 降级回写

> 本节覆盖 §3/§4.1/§5 中直接写 `HWND/HDC/HGLRC`、`helperDc()`、`presentHwnd`
> 的历史表述。Win32 行为零改动；新增 Linux EGL headless 的设备契约边界。
> 架构依据 `docs/portability/02` rev.3，部署证据见 doc12 §18。

- **句柄替换**：公开/公共契约的 `HWND` → `GlNativeHandle`，`HDC` → `GlDrawable`，
  `HGLRC` → `GlContext`（均为 `void*` 不透明类型）。`CtRenderDeviceGl` 的
  `GlSurface` 改为 `{id, native, drawable, pixelFormat, swapW, swapH}`；`Impl`
  的 `presentHwnd/presentDc` 改为 `presentNative/presentDrawable`。所有
  `GetDC` / `IsWindow` / `SwapBuffers` / `ReleaseDC` / `GetClientRect` /
  `GetPixelFormat` / `SetPixelFormat` 由 `CtGlPlatform` 的 surface 方法承担。
- **切换与回滚**：`switchSurfaceDrawable()` 删除 `HDC rollbackDc` 形参；失败时
  用平台记录的 `currentDrawable()` / `getCurrentContext()` 回滚；
  `selectSurface(kNoSurfaceId)` 与析构切回 `platform.offscreenDrawable()`。
- **Win32 保持不变**：`gl/win32/ct_gl_platform_win32.cpp` 内部仍使用同一套
  HWND/HDC/HGLRC 流程与像素格式兼容规则；`rhi_gl_present_tests` 仍为 Win32-only，
  P1-P6 用例不改。
- **Linux B2 降级**：`CtGlPlatformEgl::supportsSurfaces()` 为 false。
  `registerSurface({0x1})` 等伪/空 handle 仍返回 `kSurfaceNotAttached`；
  `selectSurface(id != kNoSurfaceId)` 与 `unregisterSurface()` 返回
  `kUnsupportedOperation`；`readDefaultFramebufferForTest()` 返回 false；
  离屏 `present()` / `blitColorTargetToBackbuffer()` 仍为成功 no-op。
- **CI**：`portable.yml` 的 `linux-gl` job 全量 ctest 并显式拒绝
  `rhi_gl_tests` 77-skip；Win32 GPU CI 的 `rhi_gl_present_tests` 注册门禁不变。

---

## 16. rev.6：A 阶段 Linux X11/EGL 窗口 present 架构

> B-UI 已提供原生 X11 窗口；本节把 B2 的“Linux 无 surface”降级收窄为
> “未启用 X11 桥接时降级”。§15 的历史表述仅对 `CRISP_UI_X11=OFF` 构建成立，
> Win32 WGL 行为与公共 RHI 接口零改动。本节是 `docs/ui/16` D7 预见的
> “另立 present 规范”，只扩展 RHI 消费路径，不改写 UI 平台不变量。

### A-D1：共享原生句柄载体

- 新增无 Xlib 依赖的 POD `crisp::platform::CtX11WindowHandle`，字段用项目
  `m_` 前缀：`m_magic` / `m_generation` / `m_display`（不透明 `void*`）/
  `m_window`（`std::uintptr_t`），放在 `src/platform/`，通过既有 `src/`
  include root 由 UI 与 RHI 共同包含。`m_generation` 由 UI 创建窗口时用进程内
  atomic 计数分配，用来区分地址复用；公开注释必须是英文 Doxygen，明确借用/
  不得释放。
- `CtPlatformWindowX11` 持有该 POD，构造成功后填字段，并提供**借用语义**的
  `void* nativeHandle() const noexcept`。访问器只存在于具体 X11 类，不进入
  `CtPlatformWindow` 基类或 `CtRhiPaintBackend` 路径；所有权仍归窗口对象。
- EGL 读取顺序固定为：非空 → 对齐 → 低地址阈值拒绝 → 读取 `m_magic` →
  `m_window != 0`。伪句柄 `0x1` / `0x1234` 在读取 magic 前被拒绝，绝不解引用。
- 生命周期契约：窗口对象必须活到对应 surface `unregisterSurface()` /
  `detachSurface()` 与设备析构之后；表项只借用 native 指针，不拥有窗口。

### A-D2：EGL 平台分支与配置

- 仅在 `UNIX AND NOT APPLE AND CRISP_UI_X11` 时给 EGL TU 定义
  `CRISP_RHI_EGL_X11`，并通过 source property 与 `CRISP_RHI_OPENGL` 一并
  组装；不新增第三个 GPU/UI 开关。
- 保持既有 `initializeDisplay()` 的 surfaceless-first 默认路径不变。仅当
  `CRISP_RHI_EGL_X11` 且运行时 `EGL_PLATFORM=x11`（只由 present 测试 target
  设置）时，改走 `eglGetPlatformDisplayEXT(EGL_PLATFORM_X11_KHR,
  EGL_DEFAULT_DISPLAY, nullptr)`；失败则回退原路径并令窗口能力为 false。
- `chooseConfig()` 按**实际选中的 display**决定 surface bit：X11 display 成功
  才用 `EGL_WINDOW_BIT | EGL_PBUFFER_BIT`，否则逐字维持仅 `EGL_PBUFFER_BIT`，
  保证 `rhi_gl_tests` 的离屏探针不回归。
- `supportsSurfaces()` 返回“X11 display 已选中且窗口配置成功”，不是编译期 true。

### A-D3：surface 生命周期

- EGL 平台内用固定容量数组（4 项，对齐 RHI6 表面上限）记录
  `EGLSurface` / native 指针 / magic / window / generationSnapshot；不在热路径
  分配。`generationSnapshot` 直接复制窗口 POD 的 `m_generation`，不使用全局
  EGL 计数，避免一个窗口的 create/destroy 让其它已登记项失效。设备层仍是
  surface id 与上限的唯一真相，数组只镜像 EGL 对象绑定。
- 无窗口能力态（`m_x11Display == false` 或配置无 window bit）下，
  `isValidSurface()` 对任何句柄返回 false，`createSurface()` 返回
  `kUnsupportedOperation`，保持 rev.5 降级语义。
- `isValidSurface(native, nullptr)` 是设备 `createSurface()` 前的**句柄准入**：
  执行 A-D1 的 POD 校验与 `m_window != 0`，不查表；新窗口才不会被拒绝。
  `drawable != nullptr` 时额外要求表项 magic/window/native 匹配且
  `generationSnapshot` 等于当前句柄 POD 的 `m_generation`。
- `createSurface()` 通过准入后调用 `eglCreateWindowSurface`，用
  `eglQuerySurface(EGL_WIDTH/EGL_HEIGHT)` 回填客户区并登记表项；表满返回
  `kResourceLimit`，创建失败返回 `kDeviceCreationFailed` 且输出全零。
- `destroySurface()` 清表并 `eglDestroySurface`；`getSurfaceSize()` 每次重新
  `eglQuerySurface`；`swapBuffers()` 只按登记项生效，对离屏 pbuffer 仍成功
  no-op；`destroyContext()` 先清全部窗口 surface 再销毁 context/display。
- P6 的 X11 失败用例使用 `m_window = 0` 的合法载体，禁止使用已销毁窗口地址。

### A-D4：公共契约与降级不变量

- `GlNativeHandle` / `GlDrawable` / `GlContext` 仍是 `void*`；`CtGlPlatform`
  与 `CtRhiSurfaceHandle` 接口零改动。设备层不保存 generation，以 A-D1 的
  生命周期契约为前提：窗口对象不得先于 `unregisterSurface()` / `detachSurface()`
  或设备析构被销毁。
- `CRISP_UI_X11=OFF` 的 Linux 构建完全不包含 X11 符号，降级行为与 rev.5 一致：
  `supportsSurfaces()` false、伪句柄 `kSurfaceNotAttached`、离屏 present no-op。
- 不引入 Qt / moc / qmake；X11 窗口由 `crisp::ui` 提供，RHI 只消费 POD 句柄。

### A-D5：测试与 CI

- `rhi_gl_present_tests` 守卫放宽为
  `CRISP_RHI_OPENGL AND (WIN32 OR (UNIX AND NOT APPLE AND CRISP_UI_X11))`；
  X11 分支给该 target 链接 `crisp::rhi` / `crisp::ui` / `crisp::event`，并沿用
  `crisp::ui` 的 `src/` include root 与 `CRISP_UI_X11` 定义。
- 测试文件用平台适配层统一 `createPresentWindow` / `attachWindow` /
  `registerWindow` / `clientSize` / `resizeWindow` / `destroyWindow`：
  Win32 仍走 HWND，X11 走 `std::unique_ptr<CtPlatformWindowX11>` 与
  `nativeHandle()`；窗口析构前必须先 `kit.dev.reset()`。X11 `resizeWindow`
  在 XResizeWindow 后调用 XSync，保证 `eglQuerySurface` 观察到新客户区。
- 新增 `portable.yml` 的 `linux-gl-present` job：apt 安装
  `libx11-dev libegl-dev libegl-mesa0 libgl1-mesa-dri libgl1-mesa-dev xvfb xauth`；
  同时打开 `CRISP_RHI_OPENGL=ON` 与 `CRISP_UI_X11=ON`，在 `xvfb-run -a` 下
  运行全量 CTest。present target 的 `ENVIRONMENT` 设为
  `EGL_PLATFORM=x11;LIBGL_ALWAYS_SOFTWARE=1`，其余 target 仍用全局
  `EGL_PLATFORM=surfaceless`。
- 注册门禁要求 `rhi_gl_tests` 与 `rhi_gl_present_tests` 均出现；运行门禁要求
  二者均非 `***Skipped`，并用 `--no-tests=error` 拒绝空过滤。
- 现有 `linux-gl` 保持 `CRISP_UI_X11=OFF`、`linux-ui-native` 保持
  `CRISP_RHI_OPENGL=OFF`，`ci.yml` / `quality.yml` 所有非 X11-present job 继续
  显式 `CRISP_UI_X11=OFF`；三者互不替代。

### A-D6：验收清单

| ID | 判据 |
|----|------|
| V1 | Win32 本地全量 ctest 18/18，WGL present 用例与 `gpu-opengl` job 无回归 |
| V2 | `linux-gl` job 的 `rhi_gl_tests` 注册且非 skip，`rhi_gl_present_tests` 不注册 |
| V3 | `linux-gl-present` job 的 `rhi_gl_tests` / `rhi_gl_present_tests` 均注册且非 skip |
| V4 | X11 present P1–P6、RHI6 双窗口、RHI7 sRGB 镜像用例全部通过 |
| V5 | 伪句柄 `0x1` / `0x100` / `0x1234` 在 X11 分支仍返回 `kSurfaceNotAttached`，无越界解引用 |
| V6 | 窗口生命周期、`EGL_PLATFORM=x11` env 隔离与非 present job 的 OFF 门禁均被文档与 CI 覆盖 |
| V7 | 代码审计与代码审查 PASS；CI / Portable / Quality 全绿后回写 `DEPLOYED_OK` |

---

## 17. A 阶段验收回写（rev.6）

| 项 | 结果 |
|----|------|
| 实现范围 | `src/platform/ct_x11_window_handle.h` 共享 POD；X11 窗口借用句柄与世代；EGL X11 窗口 surface 表；跨平台 present 测试适配；`linux-gl-present` job |
| 质量门禁 | 代码审计多轮 REJECT/WARN 全部修复至 PASS；代码审查 PASS；本地 Win32 全量 ctest 18/18 |
| Linux 无回归 | `linux-gl` 保持 `CRISP_UI_X11=OFF` 与 surfaceless，`rhi_gl_tests` 注册且非 skip，`rhi_gl_present_tests` 不注册 |
| Linux 窗口 present | `linux-gl-present` 在 xvfb 下同时启用 `CRISP_RHI_OPENGL` / `CRISP_UI_X11`，`rhi_gl_tests` 与 `rhi_gl_present_tests` 均注册且非 skip，P1–P6 / RHI6 / RHI7 全通过 |
| 远端证据 | `6625979` 上 CI #43（`47605569722`）、Portable #43（`47605569701`）、Quality #43（`47605569681`）全绿，无错误 annotation |

结论：A 阶段满足 A-D1–A-D6 全部验收项，Linux GL 窗口 present 状态为 `DEPLOYED_OK`。

---

ARCH_PROPOSED_READY_FOR_REVIEW
IMPLEMENTED_READY_FOR_CI
DEPLOYED_OK
