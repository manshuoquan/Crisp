# RHI4 OpenGL 后端（crisp::rhi）架构规范

> 权威依据：[11-rhi-architecture.md](./11-rhi-architecture.md) §4.6（`CtRenderDevice` 接口）/ §5.0（持久颜色目标 + 整目标拷贝）/ §5.2（分段上传、单批）/ §5.4（坐标契约）/ §9A（着色器与 GL 函数表）/ §11（RHI4 里程碑：OpenGL 设备，验收"同 RHI2"）、`AGENTS.md` 六项设计原则。
> 前置：RHI1a / RHI1b / RHI2 / RHI3 全部 `DEPLOYED_OK`（Null + Ref + D3D11 设备；ctest 16/16）。
> 版本：**rev.10**（rev.7 经第七次架构审查 PASS，`READY_FOR_IMPLEMENTATION`；rev.8 为 RHI4a 实现回写，见 §17.8；rev.9 为 RHI7 sRGB 回写；rev.10 为 B 阶段跨平台 GL 平台抽象回写，见 §18）。审查闭环见 §17.1–§17.8，B 阶段部署见 §18。
> 本文是 RHI4 的**权威实现依据**：与 11 号文档冲突时以本文为准，偏差见 §2 登记。

---

## 1. 范围与目标

### 1.1 交付（RHI4 = OpenGL 3.3 core 离屏设备）

| 编号 | 目标 | 判据（可测，写明边界） |
|------|------|------------------------|
| R4-G1 | **跨后端像素一致** | 同一份"仅含不透明实心填充（`alpha == 255`）"的 `CtPaintCmd` 流，**GL 设备与 `CtRenderDeviceRef` 逐像素相同**（与 RHI2 的 D3D11 判据逐字相同） |
| R4-G2 | **接口零改动** | `ct_render_device.h` / `ct_rhi_types.h` 的 `CtRenderDevice` **虚方法签名零改动**；`CtRhiPaintBackend` / `CtPainter` / 控件层零改动；既有 `rhi_tests`（Null 12 + Ref 13 + atlas 14 + paint backend 15 + pixel compare 5 = **59** 个 `TEST_CASE`；D3D11 的 8 个在独立目标 `rhi_d3d11_tests`）**零修改仍全绿**。涉及既有文件的两处改动都是**纯新增**：工厂用例补一条 `kOpenGL` 断言、`tests/rhi/main.cpp` 补一段 `#ifdef` 探针。**`CRISP_RHI_OPENGL` 只能定义在 `rhi_gl_tests` 目标上**——若定义到 `rhi_tests`，`main.cpp` 的 `return 77` 会让那 59 个 GPU 无关用例在无 GL 的机器上整体 skipped，直接违反本判据 |
| R4-G3 | **零第三方依赖** | **不 include 任何 `<GL/*>` 头**、不引入 GLEW/glad/glfw/SDL；函数表为自研最小 loader（§4） |
| R4-G4 | **单一失败通道** | 引导失败返回 `nullptr` + `CtRhiError`；**无异常跨 RHI 边界**（含 `readRenderTarget` 的分配，§8.3）；**引导失败不得残留任何 HWND/HDC/HGLRC**——由**用例 23** 断言（`liveDeviceCountForTest() == 0` + 连续 N 次失败后仍能成功建一个设备）；OpenGL 不可用的机器上 `rhi_tests` 仍全绿 |
| R4-G5 | **可观测性** | GL 错误码经 `glGetError` 收敛为 `CtRhiError`（§9）；诊断访问器可读最近一次 GL 错误、缺失入口名与实际 GL 版本 |
| R4-G6 | **热路径零堆分配** | 一帧 N 条命令 → `beginFrame`/`uploadVertices`/`draw`/`endFrame` 的 `operator new` 计数为 **0**；`readRenderTarget` 在**暂存已存在**时也为 0（§8.1 有精确的分配点表，复用 `tests/rhi/rhi_alloc_tracking.cpp`） |

### 1.2 非目标（Non-Goals）

| 能力 | 归属 / 依据 |
|------|-------------|
| **窗口 swap chain 与 `present`**（`wglSwapBuffers`） | **RHI4 不做**。GL 后端是**离屏**设备：`attachSurface(非空句柄)` 返回 `kUnsupportedOperation`；`blitColorTargetToBackbuffer` / `present` 为 `kOk` no-op（离屏时"目标即图像"，与 D3D11 未绑窗口时一致）。窗口路径留 RHI5（§16），与 RHI2→RHI3 的拆分同构 |
| OpenGL 2.1 / ES / 兼容 profile 回退 | 只有 **`>= 3.3 core`** 一条路径（§3.3）；拿不到即 `kDeviceCreationFailed` |
| MSAA / 深度 / 模板 / 计算 | 与 G1 冲突或非目标（11 §1.2）；特性位 `kMsaa` 恒 false |
| sRGB framebuffer | **已由 RHI7 以 additive format 落地**（docs/ui/15 `DEPLOYED_OK`）：仍是 `GL_RGBA8` 且 `GL_FRAMEBUFFER_SRGB` 保持关闭，编码在 CPU 写入路径完成；本规范的 GL 状态基线不变 |
| 跨 context / 跨设备资源共享 | 每设备私有 context，资源不共享（§7.4）；需要共享时要显式设计，首版不做 |
| 纹理 mipmap / 各向异性过滤 | NEAREST + CLAMP_TO_EDGE 是像素一致的前提（11 §9A） |
| 多线程渲染 / 延迟 context | 11 §6：绘制固定 UI 线程，无 DDL |
| GLES / EGL / Linux GLX | 首版只交付 Win32 WGL（平台层例外条款：`gl/win32/` 可 include `<windows.h>`）；B 阶段已通过 `CtGlPlatform` 增加 Linux EGL surfaceless 实现，见 §18 |

### 1.3 与 RHI2 的对称性（同一契约、不同 API）

| 契约点 | RHI2（D3D11） | RHI4（OpenGL） |
|--------|---------------|----------------|
| 上下文/设备引导 | `D3D11CreateDevice`（HW → WARP 回退） | 隐藏辅助窗口 + WGL 3.3 core context（§3） |
| 着色器 | `D3DCompile` 运行期编译 HLSL | 内嵌 GLSL 源码运行期编译（`#version 330 core`） |
| 持久颜色目标 | `createTexture(renderTarget=true)` + RTV | 同签名；GL 侧为 FBO 的 color attachment |
| 分段上传 | 动态 VB + `Map(WRITE_DISCARD)` | 流式 VBO + 每段 orphaning（`glBufferData(nullptr)`） |
| 读回 | staging 纹理 + `CopyResource` + `Map` | FBO 绑定 + `glReadPixels` **直接写设备持有的缓冲**（§8.3） |
| 交换链 | RHI3 真实窗口 | **不做**（§1.2） |
| 每帧绘制数 | `draws == 同 (管线,纹理) 连续段数` | 相同（同一份 `CtRhiPaintBackend`） |
| 线程守门 | `CtThreadAffinity` 断言 | 相同 + 每次入口 `m_ctx.ensureCurrent()`（归属由线程亲和决定，current 由入口保证，§3.4b I2） |

> 因为上层 `CtRhiPaintBackend` 是后端无关的单一实现，RHI4 的正确性等价于"逐方法语义对齐 + 像素一致"。RHI4 **不新增任何 UI 语义**。

---

## 2. 与 11-rhi-architecture.md 的偏差登记

| # | 11 号文档的说法 | RHI4 定案 | 原因 |
|---|----------------|-----------|------|
| E1 | §9A "GL 函数表：自研最小 loader（**约 25 个入口**）" | **49 个 GL 入口 + 2 个 WGL 扩展入口**（精确清单见 §4.2；另有 **5 个**直接链接 `opengl32` 的 `wgl*`，含归属判定用的 `wglGetCurrentContext`） | 原估算只数了与 D3D11 对等的 1.1 子集；FBO / VAO / 着色器 / `glReadPixels` 全是扩展或 3.x 入口，实际远多于 25。清单可逐条审计 |
| E2 | §9 文件清单只有 `gl/ct_render_device_gl.h/.cpp` | **增加** `gl/ct_gl_api.h`、`gl/ct_gl_loader.h/.cpp`、`gl/ct_gl_context.h/.cpp` | loader 与 WGL 引导必须能**独立审计/单测**（引导 9 步 + 回滚表是失败高发区，混在近千行设备实现里不可审） |
| E3 | §4.1 `CtRhiError` 列举到 `kResourceLimit`（0–8） | **追加 `kUnsupportedOperation = 10`**（既有 0–9 值不变；`kNotInitialized = 9` 是 11 §20-D5 后续追加的） | RHI4 离屏范围下 `attachSurface(窗口句柄)` 需要一个诚实的错误码；复用 `kSurfaceNotAttached` / `kSwapChainFailure` 会谎报原因。`toString` 的 `switch` 无 `default`，追加枚举会触发 `-Wswitch` 警告，**强制**实现同步更新 |
| E4 | §5.4 曾写"OpenGL 在投影里翻转" | **定案（11 §5.4 已同步本结论）**：GL 的投影取 `ndc.y = 2y/h - 1`（D3D 的反号形式），使 UI y 与 GL 窗口 y 恒等；因此 `glScissor` 与读回行序都无需翻转（§6.1） | 照抄 D3D 的 `ndc.y = 1 - 2y/h` 会让读回缓冲区上下颠倒，必须再翻一次行；反过来写投影可一次性消掉两个转换点。这是本文件对 11 号最关键的技术修正。**残留代价**（窗口坐标中整幅镜像）已在 §6.1 显式登记给 RHI5 |
| E5 | §8 "OpenGL 离屏：像素一致（同 D3D11）" 只有一句 | **补可判据 + 状态基线清单**（§6.3） | 像素一致不是"调 API"能保证的：`GL_DITHER` / `GL_MULTISAMPLE` / sRGB / 采样过滤 / `PACK_ALIGNMENT` 任一未固定都会静默偏移 1 个 LSB |
| E6 | §8.1 `CRISP_GPU_TESTS` | 实际选项名 **`CRISP_RHI_OPENGL`**（与已落地的 `CRISP_RHI_D3D11` 对齐） | 11 §20-D11 已为 D3D11 登记过同类文档漂移；GL 沿用同一命名法，避免第三个名字 |
| E7 | §9A 只说"不引入 GLEW/glad" | **加强为"不 include 任何 `<GL/*>` 头"**：GL 类型/常量/PFN 全部本地最小声明（§4.1） | 原审查时 `windows-latest` 为 MSVC + Windows SDK（无 `GL/glcorearb.h` / `GL/wglext.h`）；P2 后 Windows CI 改为 MSYS2 MINGW64 core-only，自研声明仍成立且不依赖系统 GL 头 |
| E8 | §5.2 只描述 D3D11 的 DISCARD 上传 | **补 GL 等价物**：每段 `glBufferData(size, nullptr, GL_STREAM_DRAW)`（orphaning）+ `glBufferSubData`（§8.2）。RHI7 对 sRGB 目标在这段路径上追加 256 顶点栈缓冲的 CPU 编码，仍保持零堆分配（docs/ui/15 rev.2） | GL 没有 Map/DISCARD；orphaning 是等价语义，必须写明，否则实现者会用 `glBufferSubData` 直接覆盖而引入管线停顿 |
| E9 | §9A 未说明 R8 atlas 在 GLSL 里怎么采样 | **补**：GLSL 330 `sampler2D` 采样 R8 → 取 `.r` 通道（§6.4） | D3D11 用 `Texture2D<float>` 直接返回单通道；GL 无单通道采样器类型，取错通道会画出全黑字形 |
| E10 | §4.4 `uploadTexture` 未规定行距处理 | **GL 用 `GL_UNPACK_ROW_LENGTH` 零拷贝**（D3D11 是重排缓冲） | atlas 暂存行距 = `kMaxGlyphExtent`（64），在 GL 上可直接声明行距，省掉一次分配与一次 memcpy。**该路径由用例 7 专门覆盖**（R8 + 64 B 行距），否则本条只是文字承诺 |
| E11 | §4.2 `createTexture` 未约束"R8 + renderTarget" | **GL 拒绝 `kR8Unorm` + `renderTarget = true`**（`kUnsupportedFormat`）——这是 GL **新增**的拒绝条件 | 上游从不这么用（atlas 页只采样，`initPages` 建页时 `renderTarget = false`）。**注意这是范围决策不是能力限制**（GL 3.0 起 R8 本就可做颜色附件）：一旦允许，`readRenderTarget` 就要按附件格式分叉出 `GL_RED` 读路径，而没有任何调用方需要它。**不宣称"唯一差异"**——另有 E16 的**四条**登记、以及本后端新增的 `GL_MAX_TEXTURE_SIZE` 校验（§5.2），都是真实差异 |
| E12 | §9 文件树 `gl/ct_render_device_gl.h/.cpp (if(WIN32) or Qt6_FOUND)` | RHI4 首版只交付 Win32/WGL；B 阶段已由 `docs/portability/02` 扩展 Linux EGL surfaceless，公共层不感知平台，见 §18 | `Qt6_FOUND` 那半句会让实现者以为要写 X11/GLX 路径；B 阶段选择 EGL 而非 GLX，且不依赖 X11/GBM/Qt |
| E13 | §4.1 未定义 `enableDebugLayer` 在 GL 上的语义 | **已定案**（不再是开放问题）：`true` = 每个公开入口后查一次 `glGetError` 并让错误影响返回值；`false` = 只在 `endFrame` 与资源创建尾部查（§9.1） | GL 3.3 没有 `KHR_debug`；D3D11 的 debug layer 是驱动提供的能力，GL 只能用"手动查错 + 改变返回值语义"表达。若继续留作开放问题，`endFrame` 的返回值就是未定义契约 |
| E14 | §4.4 `uploadTexture` 的校验未列举 | **GL 比 D3D11 多两条校验**：`bpr % bpp != 0` → `kUnsupportedFormat`、`bpr/bpp < region.width` → `kResourceLimit`（D3D11 只校验区域、不看行距） | D3D11 用 `UpdateSubresource`（按 `bytesPerRow` 直接寻址，行距小会读到相邻行而不报错）；GL 用 `GL_UNPACK_ROW_LENGTH`，行距不足会**静默错图**。上游（`ct_glyph_atlas.cpp`）的 `bytesPerRow = kMaxGlyphExtent` 恒满足，因此这两条只防误用 |
| E15 | §3 引导期没有任何"同线程只允许一个 GL 设备"的约束 | **新增不变量 I1**：同线程最多一个存活 `CtRenderDeviceGl`，第二个 `create()` 返回 `kResourceLimit`（§3.4b） | GL 的"current context"是**每线程唯一**的槽位。同线程建两个设备，后者的 context 会把前者的替换掉，此后对前者的任何 GL 调用都作用在错误的 context 上 → UB。这是 GL 与 D3D11 的结构性差异（D3D11 的 device 是引用计数对象，无此限制） |
| E16 | §4.2 `createBuffer` / `createPipeline` / `createTexture` 的失败面未与 D3D11 对照 | **四条登记差异**：① `createPipeline` 在 D3D11 上会因着色器编译 / InputLayout 创建失败返回 `kDeviceCreationFailed`；GL 的管线是**纯值对象**（不编译、不建 GL 对象），无此分支。② 三者仍各有一次 **`new (std::nothrow)` 包装分配**，失败 → `kOutOfDeviceMemory`（与 D3D11 同，**不是差异**，但写清以免被当成遗漏）。③ `createBuffer`：D3D11 的 `sizeBytes == 0` 直落 `kOutOfDeviceMemory` 且**一切失败 blanket 映射**为该码；GL 的 `glBufferData(0)` 合法（成功），失败经 §9.1 映射表分叉。④ `createTexture`：D3D11 会因 SRV/RTV 创建失败返回 `kDeviceCreationFailed`；GL 没有 SRV/RTV 概念，改为**新增 `GL_MAX_TEXTURE_SIZE` 超限 → `kResourceLimit`** | ①②是"GL 管线是值对象"的必然结果；③④是"GL 有更细错误通道 / 无 SRV-RTV"的必然结果。全部登记，避免"逐字对齐 D3D11"造成误判 |
| E17 | §4.2 `CtRhiPipelineDesc` 的 `blend` / `scissorEnabled` 语义未被任何既有后端实现 | **GL 也忽略这两个字段**（与 D3D11/Ref 一致）：混合恒按预乘启用、裁剪恒按 `cmd.scissor` | 现有 D3D11 在 `beginFrame` 一次性 `OMSetBlendState`、`ScissorEnable = TRUE` 恒定，`draw` 从不读这两字段；Ref 恒预乘混合、只按 `cmd.scissor` 裁剪。若 GL 按管线双向设置，则 `blend == kNone` 或 `scissorEnabled == false` 的调用在 GL 与 D3D11/Ref 上**像素不同**，破坏 §1.3 的"同一契约"与 G1 可推广性。当前上游（`CtRhiPaintBackend`）只用预乘 + 整帧 damage，两端**实际一致**；但契约必须写死"忽略"，否则实现者会自作聪明地实现它 |

---

## 3. 平台与上下文引导（Win32 / WGL）

### 3.1 为什么必须有窗口

Windows 上没有"无表面"的 OpenGL：**创建 context 必须有一个 HDC**。因此 GL 设备在 `create()` 内部自建一个**隐藏辅助窗口**（只用于拿 DC 与承载 context），**不显示、不进入消息泵、不属于 UI3 的 `CtPlatformWindow`**。

```mermaid
graph LR
    A["CtRenderDeviceGl::create"] --> B["辅助窗口<br/>16x16 WS_POPUP（不显示）"]
    B --> C["GetDC + PIXELFORMATDESCRIPTOR<br/>+ ChoosePixelFormat + SetPixelFormat"]
    C --> D["wglCreateContext<br/>（临时 context）"]
    D --> E["glResolveWgl +<br/>wglCreateContextAttribsARB<br/>3.3 core"]
    E --> F["wglMakeCurrent(core)<br/>wglDeleteContext(temp)"]
    F --> G["glResolve：解析 49 GL 入口<br/>逐个校验非空"]
    G --> H["版本/尺寸自检 + GLSL 编译<br/>VAO / VBO / FBO + 状态基线"]
    H --> I["设备就绪"]
```

### 3.2 引导时序（9 步，逐步契约）

> **纪律**：`create()` 返回 `nullptr` 之前，**不得残留任何 HWND / HDC / HGLRC / GL 名字**。全部回滚都走 RAII（`CtGlContext` 管句柄、空壳设备析构管 GL 名字），因此 `create()` 里**不写任何回滚代码**——`return nullptr` 就是全部回滚（§3.6b）。下面"失败 →"列只给错误码。

| 步 | 动作 | 失败 → |
|----|------|--------|
| 1 | `RegisterClassExW`（类名 `CRISP_RHI_GL_HELPER`，`DefWindowProcW`）；`ERROR_CLASS_ALREADY_EXISTS` 视为成功（第二个设备不该失败） | `kDeviceCreationFailed` |
| 2 | `CreateWindowExW(0, kClassName, L"crisp_rhi_gl", WS_POPUP, 0, 0, 16, 16, nullptr, nullptr, hInstance, nullptr)`，**不调用 `ShowWindow`** | `kDeviceCreationFailed` |
| 3 | `GetDC(hwnd)`；按 §3.4 填 `PIXELFORMATDESCRIPTOR`；`ChoosePixelFormat` → `SetPixelFormat` | `kDeviceCreationFailed` |
| 4 | `wglCreateContext(dc)` + `wglMakeCurrent(dc, temp)`（临时 context，只为让 `wglGetProcAddress` 可用） | `kDeviceCreationFailed` |
| 5 | `glResolveWgl(api, module)`：解析 `wglGetExtensionsStringARB` / `wglCreateContextAttribsARB`；要求扩展串含 `WGL_ARB_create_context`（`module` = `GetModuleHandleW(L"opengl32.dll")`，在 `CtGlContext::create` 内取得） | `kDeviceCreationFailed` + 记缺失名 |
| 6 | `wglCreateContextAttribsARB`：`MAJOR=3, MINOR=3, PROFILE_MASK=CORE_PROFILE, FLAGS=0` | `kDeviceCreationFailed` |
| 7 | `wglMakeCurrent(dc, core)`，成功后 `wglDeleteContext(temp)` 并把 `tempCtx` 置空（防重复删除） | `kDeviceCreationFailed` |
| 8 | `glResolve(api, module)`：解析 49 个 GL 入口并逐个校验非空（§4.3） | `kDeviceCreationFailed` + 记缺失名 |
| 9 | 自检 `GL_MAX_TEXTURE_SIZE >= 512` **且实际 `GL_VERSION >= 3.3`**；编译两条内建 GLSL（§6.4）；创建 VAO + 流式 VBO + FBO；建立 §6.3 的状态基线 | `kDeviceCreationFailed` / `kOutOfDeviceMemory` |

> 步 9 的 `GL_MAX_TEXTURE_SIZE` 下限值取 `max(512, max(desc.surfaceSize.width, desc.surfaceSize.height))`：512 是 atlas 页尺寸，表面尺寸是持久颜色目标尺寸。任一超限即 `create()` 失败（不是等到 `createTexture` 才失败），这样引导期的自检与后续资源创建规则一致。**这也是用例 23 的注入点**（传一个超大 `surfaceSize` 让步 9 确定性失败）。

**为什么用"临时 context 拿扩展函数指针"**：`wglGetProcAddress` 只有在**存在 current context** 时才能返回 ICD 入口。这是 WGL 的硬约束，不是风格选择。

**为什么 3.3 core 建好后还要再查版本**：`wglCreateContextAttribsARB` 请求 3.3 core 时驱动**可能**返回更高版本（合法），也可能有实现回落。显式解析 `GL_VERSION` 的 major/minor 让"我们真的拿到了 ≥ 3.3"成为**可断言的事实**而不是假设。

### 3.3 版本裁决：只支持 `>= 3.3 core`

| 选项 | 裁决 | 理由 |
|------|------|------|
| **3.3 core 或更高 core** | ✅ **唯一目标** | VAO + FBO + `#version 330` 全覆盖；2010 年后的 Windows 驱动普遍支持（Intel HD 3000+ / 任何独显）。**测得 4.x/4.6 时照常接受**（§3.2 步 9 只要求 `>= 3.3`） |
| 3.2 core | ❌ | 没有额外收益，3.3 只多一个 GLSL 版本号 |
| 4.x 专属特性（DSA / `glCreateBuffers` 等） | ❌ | 需要版本分支与第二套入口；收益为零（只有 2 条绘制路径）。4.x 设备仍走 3.3 路径 |
| 2.1 + 兼容 profile | ❌ | 无核心化 FBO、无 VAO、GLSL 另写一份 → 双份着色器与双份状态机；与"零分支"目标冲突 |
| 探测实际版本并自适应 | ❌ | 让像素一致契约变成运行期变量；11 §1 的 G1 要求确定性 |

**失败即降级**：拿不到 `>= 3.3 core` → `kDeviceCreationFailed` → 调用方（`createRenderDevice` 的使用者）回退 D3D11 或 PixelBuffer（11 §1.1 的 G6）。

### 3.4 像素格式的两个硬陷阱

> 编号说明：本节用 `3.4b`、`3.5b` 两个子编号插入新内容，是为了不重排既有小节号（§3.5/§3.6 被多处引用）。

**陷阱 1：`SetPixelFormat` 每窗口只能调用一次。** 第二次返回 FALSE 且 `GetLastError` 无意义。因此：

- 辅助窗口**每设备新建**，绝不复用全局单例窗口；
- 不做"先试 format A，失败再试 B"的循环（会撞上"已设置"而误判）；
- `PFD_DOUBLEBUFFER` 只是为了让部分驱动接受 format；**我们从不 swap**（离屏）。

**陷阱 2：`PIXELFORMATDESCRIPTOR` 必须显式给全关键字段。** 事实校正（rev.2 曾把这里写反）：`PFD_TYPE_RGBA == 0`、`PFD_TYPE_COLORINDEX == 1`（`wingdi.h`），所以零初始化**恰好**得到正确的 `iPixelType`；真正的风险是 **`nSize` 漏填**（`ChoosePixelFormat` 直接失败）与 **`dwFlags` / `cColorBits` / `cAlphaBits` 漏填**（得到一个能建 context 但 color 位深不对的格式 → 渲染结果与 Ref 不符）。仍然**逐字段显式赋值**，理由是"不依赖零值语义"而不是"零值会错"：

| 字段 | 值 | 漏填/漏改的后果 |
|------|----|-----------------|
| `nSize` | `sizeof(PIXELFORMATDESCRIPTOR)` | **`ChoosePixelFormat` 直接失败** |
| `nVersion` | `1` | 部分驱动拒绝 |
| `dwFlags` | `PFD_DRAW_TO_WINDOW \| PFD_SUPPORT_OPENGL \| PFD_DOUBLEBUFFER` | 拿不到可用于 OpenGL 的格式 |
| `iPixelType` | `PFD_TYPE_RGBA`（= 0） | 语义上正确；显式写是为了不依赖零值 |
| `cColorBits` | `32` | 位深不足 → 输出与 Ref 不符 |
| `cAlphaBits` | `8` | 无 alpha 通道 → 混合/读回异常 |
| `iLayerType` | `PFD_MAIN_PLANE`（= 0） | 语义上正确；显式写同上 |
| `cDepthBits` | **`0`** | 我们只渲染到 FBO、从不用默认帧缓冲；声明 0 位深可避免驱动分配无用的深度缓冲 |
| `bReserved` / `dwVisibleMask` / `dwLayerMask` | **`0`** | 零初始化即可；显式写出意图（不依赖零值） |

### 3.4b 设备与 context 的不变量（I1–I4）

GL 没有"上下文无关"的删除接口，因此**"哪个 context 是 current"决定了一切**。必须把这条变成明写的不变量，否则实现者会在同一线程建两个设备后到处触发跨 context 操作。

| 不变量 | 内容 | 违反后果 |
|--------|------|----------|
| **I1：一线程一设备** | **同一个线程上最多存在一个存活的 `CtRenderDeviceGl`。** 第二个设备必须在**另一个线程**创建 | 同线程建两个设备会让后者的 `create()` 把**它自己的** core context 设为 current，此后对第一个设备调用任何 GL 接口（`createTexture`、`beginFrame`、析构删对象）都会作用在**错误的 context** 上 → UB |
| **I2：current 即归属** | 设备在**每次公开入口内**首先 `ensureCurrent()`（§3.7）；`create()` 结束时 core 保持 current | 不保证 current 就调 GL 接口 → `GL_INVALID_OPERATION` 或静默作用于别的 context |
| **I3：资源随设备 context** | 资源必须在**设备存活 且 本设备 context current** 时创建与释放（§7.3 判据 = `CtGlContext::isCurrent()`）。注意"同一线程"**不够**：同线程可能存在第二个设备（仅限独立线程测试场景，见 I4） | 跨 context 删名字 → UB（§7.2 的令牌只能防"设备已死"，防不了"current 是别人的"） |
| **I4：多设备测试的形态** | 需要"两个 GL 设备"的用例（§10.2 用例 16）**必须**在第二个线程创建第二个设备，两线程各自 `ensureCurrent()` | 同线程两设备 = 直接违反 I1，测试本身非法 |
| **I5：设备析构在创建线程** | `~CtRenderDeviceGl` 必须在**创建该设备的线程**上执行（它要 `ensureCurrent()` 才能删 GL 名字） | 异线程析构 → `ensureCurrent()` 失败 → GL 名字泄漏（不 UB，但违约）。与 11 §6 的"设备绑定创建线程"一致 |

**I1 的实现代价**：`CtRenderDeviceGl` 用 `thread_local` 计数器（或一个 `thread_local const CtRenderDeviceGl*`）记录本线程是否已有设备；`create()` 检测到非空 → 返回 `kResourceLimit`。这是**零成本**的（一个 TLS 指针），却把一整类 UB 变成可捕获的错误。

**为什么不选"支持同线程多设备"**：那需要在**每个**公开入口做 `wglMakeCurrent(本设备 core)` 的切换，即每帧至少一次 context switch；GL 的 context switch 是昂贵操作（驱动侧要 flush 状态），而我们的收益只是"测试可以省一个线程"。**不值得**，且会把"零分配/低开销"的原则推进坑里。

### 3.5 销毁顺序（**唯一权威顺序**）

```
1. m_ctx.ensureCurrent()            // 不变量 I2；空壳/无 context 时返回 false -> 跳到 3
2. m_impl->destroyGlObjects()       // 仅当 1 成功且 m_impl 非空：programs / FBO / VAO / VBO
3. *m_alive = false                 // 公告给仍存活的资源包装器（§7.2）
4. m_ctx.resetCurrent()             // 解绑（~CtGlContext 的第 1 步）
5. m_ctx.dispose()                  // 删 core → 删 temp → 释放 DC → 销毁窗口
```

> **执行者划分（唯一）**：步 1–3 在 **`~CtRenderDeviceGl` 的函数体**里显式执行；步 4–5 由 **`~CtGlContext`** 执行。`m_impl` 的析构**不碰任何 GL 接口**（它只管内存），因此不存在"双重删除"。
>
> **顺序由成员声明顺序保证**（用户声明析构 -> 成员按**逆序**析构）：`m_ctx` 必须**声明在 `m_impl` 之前**，它才会**后**析构（§5.4）。这是本节与 §5.4 必须保持一致的地方——rev.3 曾把顺序写反，使 `m_ctx` 先拆、`m_impl` 后删，等于在已销毁的 context 上调 `glDelete*`（审查 P1）。

**三条不可交换的因果**：

| 约束 | 违反后果 |
|------|----------|
| 删 GL 对象**必须在解绑之前** | 解绑后 `glDelete*` 无 current context → `GL_INVALID_OPERATION`，删除变空操作（对象只能靠 `wglDeleteContext` 兜底，文档里的"删对象"成为死代码） |
| `wglDeleteContext` 前必须 `wglMakeCurrent(dc, nullptr)` | 解绑缺失会留下悬挂 DC 关联（Debug 下表现为**下一次** `wglCreateContext` 失败） |
| `DestroyWindow` 前必须 `ReleaseDC` | 未释放的 DC 让窗口销毁不完整，同样是后续引导失败源 |

> **rev.1 的错误（审查 P1-2）**：旧 §3.5 把"解绑"写成第 1 步、把"删 GL 对象"写成第 2 步，等于让第 2 步成为死代码。§7.2 现在**只引用本节**，不再重述顺序。

### 3.5b `CtGlContext` 需要的最小接口（配合上面的执行者划分）

除 §3.7 的 `create` / `isCurrent` / `ensureCurrent` 之外，还需要两个销毁期方法，使"步 4–5"能作为独立步骤表达：

| 方法 | 作用 |
|------|------|
| `void resetCurrent() noexcept` | `wglMakeCurrent(dc, nullptr)`；对已解绑/无句柄状态是 no-op |
| `void dispose() noexcept` | 删 **core** context → 删 **temp** context（若仍在）→ `ReleaseDC` → `DestroyWindow`；每步完成后置空句柄，**幂等** |

`dispose()` 为什么必须同时删 temp：**引导步 4/5/6 失败时只有 temp 存在**（core 尚未创建），若 `dispose()` 只删 core，那个 temp HGLRC 就永远泄漏——直接违反 R4-G4"引导失败零残留"与用例 23。

`~CtGlContext()` 的实现就是 `resetCurrent(); dispose();`——把顺序固化在类型里，设备析构只负责步 1–3。

### 3.6 失败回滚表（`create()` 任一步失败时按此逆序释放）

| 失败于 | 已获取的资源 | 回滚动作（逆序） |
|--------|--------------|------------------|
| 步 1 | 无 | 无 |
| 步 2 | 类已注册 | 无（**类注册不注销**，理由见下） |
| 步 3 | HWND、HDC | `ReleaseDC` → `DestroyWindow` |
| 步 4 | + 临时 HGLRC（已 current） | `wglMakeCurrent(dc, nullptr)` → `wglDeleteContext(temp)` → `ReleaseDC` → `DestroyWindow` |
| 步 5 / 6 | 同 4 | 同上（两步都不新建系统句柄：步 5 只解析函数指针；步 6 失败时无新 context） |
| 步 7 | 临时 HGLRC、core HGLRC（core 已 current） | `wglMakeCurrent(dc, nullptr)` → 删 core（若非空）→ 删 temp（若非空）→ `ReleaseDC` → `DestroyWindow` |
| 步 8 | + 已解析入口表（无系统句柄） | 同 7（入口表是 POD，随对象销毁） |
| 步 9 | + 已编译 program / VAO / VBO / FBO | **空壳析构**（`ensureCurrent()` → `destroyGlObjects()`）→ `wglMakeCurrent(dc, nullptr)` → 删 core → `ReleaseDC` → `DestroyWindow`；`create()` 本身只 `return nullptr` |

**实现手法（强制）**：全部系统句柄放在 `CtGlContext` 的 RAII 成员里（`hwnd` / `hdc` / `tempCtx` / `coreCtx`；`dispose()` 按上表逆序、对空句柄 no-op）。

**`create()` 的所有路径都只 `return`，不手写回滚**。句柄由 `CtGlContext` 的 RAII 承担；GL 名字由**空壳设备析构**（`~CtRenderDeviceGl` → `ensureCurrent()` → `destroyGlObjects()`）承担。两者都是 RAII，因此"删 GL 对象"**不需要**在 `create()` 里显式调用——`return nullptr` 即完成全部回滚（§3.6b）。

### 3.6b 设备对象与 `CtGlContext` 的装配（**决定"何时存在设备对象"**）

`CtGlContext` 持有 `HGLRC`/`HWND`，且**不可复制、不可移动**（它声明了析构并 `= delete` 了拷贝）。因此设备不能"先建 context 再搬进去"。**定案：设备对象先构造，引导在它自己的 `m_ctx` 上原地跑**（方案 a）：

```
CtRenderDeviceGl::create(desc, err):
  1. 若本线程已有存活 GL 设备 -> err = kResourceLimit; return nullptr   // I1
  2. alive = 见下方"令牌分配"            // 全文唯一允许的 catch 点
     if (!alive) { err = kOutOfDeviceMemory; return nullptr; }
  3. device = unique_ptr<CtRenderDeviceGl>(new (std::nothrow)
                 CtRenderDeviceGl(nullptr, std::move(alive)))
     if (!device) { err = kOutOfDeviceMemory; return nullptr; }
  4. device->m_impl.reset(new (std::nothrow) Impl());   // Impl 持有 CtGlApi api
     if (!device->m_impl) { err = kOutOfDeviceMemory; return nullptr; }
  5. if (!device->m_ctx.create(device->m_impl->api, err))   // 引导步 1-7
         return nullptr;                     // 句柄由 ~CtGlContext 回滚（RAII）
  6. glResolve + 自检 + GLSL + VAO/VBO/FBO（步 8-9）：
       任一步失败 -> return nullptr;   // 空壳析构会删 GL 名字，见下
  7. 登记 TLS 计数; return device;
```

**为什么 `Impl` 在步 4 就建出来（而不是步 6 之后）**：引导步 5/6（`glResolveWgl`）与步 8（`glResolve`）都要写入 **`CtGlApi` 表**，而资源（§7.1）保存的是 `const CtGlApi*` —— 该表的生命周期必须**不短于设备**。把它放进 `Impl`（`CtGlApi api;` 成员）就自动满足：`Impl` 归设备所有、资源只借指针。**绝不能**把 `create()` 里的局部 `CtGlApi` 地址交出去（那会在 `create()` 返回瞬间悬垂）。

**令牌分配为什么允许 `try/catch`**：`std::shared_ptr` 的控制块**没有** nothrow 构造形式（C++17 无 `make_shared_nothrow`，也无法用 `new (std::nothrow)` 构造控制块）。因此 `make_shared<bool>` 是**唯一**必须捕获 `bad_alloc` 的地方：

```cpp
std::shared_ptr<bool> alive;
try { alive = std::make_shared<bool>(true); }
catch (...) { err = CtRhiError::kOutOfDeviceMemory; return nullptr; }
```

这是全文**唯一**允许的 `catch`，与其他位置一律 `new (std::nothrow)` 的规则并存，并已在 §5.2「异常」行登记。**若不做这一步，`noexcept` 的 `create()` 会因一次控制块分配而 `std::terminate`**——正是 §8.3 整段论证要避免的失败模式。

**步 6 失败为什么不再显式调 `destroyGlObjects()`**：空壳析构**本身就是 RAII**。`return nullptr` → 局部 `unique_ptr<CtRenderDeviceGl>` 析构 → `~CtRenderDeviceGl` 步 1 `ensureCurrent()` 返回 true（core 仍 current）→ 步 2 删 GL 名字 → `m_ctx` 析构回滚句柄。**一次且仅一次**。

> rev.6 曾在步 6 显式调 `destroyGlObjects()` **再** `return nullptr`，导致同一条路径上删除两次（审查 P2）。既然空壳析构已能安全删除，显式调用就是多余的，已删除。

**关键后果（必须同时成立，否则上面的时序不成立）**：

| 断言 | 原因 |
|------|------|
| `~CtRenderDeviceGl` 的步 1–3 **必须在 `m_impl == nullptr` / `m_ctx` 无效时全部 no-op** | 空壳设备（步 3 之后、步 5 之前）也会被 `unique_ptr` 析构，此时既没有 GL 对象也没有 context |
| `m_ctx.ensureCurrent()` 返回 false 时**跳过** `destroyGlObjects()` | 没有 context 就无法删 GL 名字；此时 `m_impl` 里也不可能有已建对象 |
| 步 3/4 失败**不**删 GL 名字 | 步 5/6 还没跑，不存在 GL 名字 |
| 步 6 失败**由空壳析构**删除（不显式调用） | 步 6 可能已建出 program/VAO/VBO/FBO；空壳析构的步 1–2 覆盖它 |
| `Impl::destroyGlObjects()` **必须幂等** | 防御性要求：删后把每个 id 置 0；对 `id == 0`（步 9 中途失败、尚未建出的对象）**跳过**，因此重复进入也安全 |
| **`Impl` 的构造函数只做成员置 0，不调用任何 GL** | `Impl` 在步 4 建好、步 5 才 `m_ctx.create()`；若构造期碰 GL 就会在没有 current context 时调用（`GL_INVALID_OPERATION` 或更糟） |

因此 §3.6 表中每一行的"删 GL 对象"只可能发生在**步 9 那一行**，且执行者恒为 `Impl::destroyGlObjects()`——由 `~CtRenderDeviceGl` 调用（正常析构与失败析构**都是它**），**永远不是 `Impl` 的析构函数**。

**为什么不选"让 `CtGlContext` 可移动"（方案 b）**：那要求手工维护"移动后源对象句柄全空"的契约，而这个类型存在的全部价值就是**把句柄生命周期钉死在一处**（E2）。为了装配而引入移动语义，等于把最容易出错的资源转移逻辑重新引进来。让设备先构造、`m_ctx` 原地初始化，是更小的面。

**为什么不注销窗口类**：窗口类是**进程级共享**的——注销它会让**同一进程里仍存活的另一个设备的**辅助窗口失去类，后续 `CreateWindowExW` 失败。保留一个 16×16 窗口类的注册是零成本，**显式选择不注销**。

### 3.7 `CtGlContext`（引导期 RAII，`gl/ct_gl_context.h`）

```cpp
#pragma once
#ifdef CRISP_RHI_OPENGL

#include <windows.h>   // HWND / HDC / HGLRC / PIXELFORMATDESCRIPTOR

#include "ct_rhi_types.h"   // CtRhiError (enum class: no portable fwd decl)

namespace crisp::rhi::gl {

struct CtGlApi;   ///< ct_gl_api.h (SAME class-key as the definition)

/// Owns the hidden helper window + its DC + the temporary and core GL
/// contexts. Every failure path in create() simply returns; this object rolls
/// back whatever was already acquired (section 3.6, reverse order).
///
/// SCOPE: it owns the CONTEXT, not the GL objects. The device's VAO/VBO/FBO/
/// programs are deleted by CtRenderDeviceGl's destructor BEFORE this object
/// tears the context down (section 3.5 steps 1-3), because deleting a GL name
/// requires a current context.
class CtGlContext {
public:
    /// Runs bootstrap steps 1-7 (window, DC, pixel format, temporary context,
    /// WGL extension resolution, 3.3 core context swap). On failure returns
    /// false, leaves every handle null (fully rolled back per section 3.6) and
    /// sets `err`. `api` must outlive this call: it supplies the two WGL
    /// pointers that steps 5-6 resolve and use.
    ///
    /// `CtRhiError` is declared in ct_rhi_types.h and `CtGlApi` in ct_gl_api.h;
    /// ct_gl_context.cpp therefore includes BOTH (this header only forward
    /// declares CtGlApi). `enum class CtRhiError : std::uint8_t` cannot be
    /// forward declared portably without repeating its underlying type, so this
    /// header includes ct_rhi_types.h directly.
    bool create(CtGlApi& api, CtRhiError& err) noexcept;

    /// Equivalent to `resetCurrent(); dispose();` - section 3.5 steps 4-5.
    /// The caller MUST already have deleted its GL objects while the core
    /// context was current (steps 1-3). Idempotent.
    ~CtGlContext();

    CtGlContext() noexcept = default;
    CtGlContext(const CtGlContext&) = delete;
    CtGlContext& operator=(const CtGlContext&) = delete;

    HDC dc() const noexcept { return m_hdc; }

    /// True when THIS context is the one bound to the calling thread.
    /// Compares wglGetCurrentContext() against m_coreCtx - the only reliable
    /// test, and the reason a plain std::thread::id compare is insufficient
    /// (section 7.3): another device on the same thread may be current.
    bool isCurrent() const noexcept;

    /// Makes the core context current when it is not (section 3.4b invariant
    /// I2). False when the context is gone (device already torn down).
    bool ensureCurrent() noexcept;

    /// `wglMakeCurrent(dc, nullptr)`. No-op when already unbound / no handles.
    /// Called by ~CtGlContext as its FIRST teardown step (section 3.5 step 4).
    void resetCurrent() noexcept;

    /// Deletes the CORE context, then the TEMPORARY context (bootstrap steps
    /// 4-6 can fail with only the temp one created), releases the DC, destroys
    /// the window - each step nulls its handle, so this is idempotent. Called
    /// by ~CtGlContext as its LAST teardown step (section 3.5 step 5). It does
    /// NOT touch GL objects: those belong to the device (section 3.5b).
    void dispose() noexcept;

    bool valid() const noexcept { return m_hwnd != nullptr && m_coreCtx != nullptr; }

private:
    HWND m_hwnd = nullptr;
    HDC m_hdc = nullptr;
    HGLRC m_tempCtx = nullptr;
    HGLRC m_coreCtx = nullptr;
};

} // namespace crisp::rhi::gl
#endif // CRISP_RHI_OPENGL
```

> **rev.2 的三处实现缺口（rev.3 修正）**：
> 1. `create` 声明为"steps 1–7"却同时断言"不依赖 `CtGlApi`"——步 5/6 调的正是 `CtGlApi` 的 WGL 指针。现在**显式取 `CtGlApi&`**。
> 2. `~CtGlContext` 曾写"Steps 2–7"，但步 2（删 GL 对象）**不属于它**（对象归设备）。现在写明"步 4–5"（rev.5 起为 `resetCurrent()` + `dispose()`），并由 §3.5 约束调用方先删对象。
> 3. 原来只有 `current()`（const 查询），**无法建立** current，§3.5 的步 1 无法表达。现在补 `isCurrent()` 与 `ensureCurrent()`。
>
> 另：`m_classRegistered` 是死成员（类永不注销），已删除。单独成类的理由不变：引导 9 步 + 8 种回滚组合是本后端**唯一的**失败高发区（E2），混在近千行设备实现里无法逐条审；它不依赖任何 `crisp::ui` 类型，可独立审计。

---

## 4. GL 函数表（自研最小 loader）

### 4.1 头文件策略（强制，可 grep 审计）

```
公共 src/rhi/gl/*.h / *.cpp 不得 include 任何平台头：
  <windows.h> 只允许在 src/rhi/gl/win32/
  <EGL/egl.h> / <EGL/eglext.h> / <dlfcn.h> 只允许在 src/rhi/gl/egl/
  <GL 头一律禁止>  // 不 include <GL/gl.h> / <GL/glcorearb.h> / <GL/wglext.h>
```

> 项目自己的头（`ct_rhi_types.h`、`ct_gl_api.h`、`ct_gl_context.h`、`ct_render_device.h` 等）与标准库（`<cstdint>`、`<memory>`、`<cstddef>`）当然照常 include；本条限制的是**平台/第三方**头。

两条理由**都要**成立：

1. **CI 工具链**：原审查时 `windows-latest` 默认 MSVC + Windows SDK（无 `glcorearb.h` / `wglext.h`）；P2 后 Windows CI 改为 MSYS2 MINGW64 core-only，仍不依赖系统 GL 头；
2. **MinGW 8.1**：只有 `gl.h`（1.1）+ 现成的 `glcorearb.h`，但两者不能共存，混用会出现重复定义。

因此**自己声明**用到的类型、常量与 PFN。声明规则：

| 项 | 规则 |
|----|------|
| 基础类型 | `using GLenum = unsigned int;` 等，**在 `namespace crisp::rhi::gl` 内**，绝不污染全局 |
| 调用约定 | `#ifdef _WIN64` → 空；`#else` → `__stdcall`（x86 上是硬要求，写错会崩栈；x64 上写 `__stdcall` 会触发 `-Wignored-attributes`） |
| 常量 | 只写**本文件用到**的（§4.2 表）；每个常量附来源注释（`// GL 3.3 core`） |
| 函数指针 | `PFN_glXxx` 命名，参数与返回值逐字对齐规范 |

### 4.2 精确入口清单（49 GL + 2 WGL 扩展）

> 分组只为可读；`CtGlApi` 中按此顺序排列（§4.4）。"来源"列定义解析顺序：`opengl32` = 从 `opengl32.dll` 模块导出取；`ICD` = 先 `wglGetProcAddress`，失败再回退 `GetProcAddress(opengl32)`。

| # | 入口 | 来源 | 用途 |
|---|------|------|------|
| 1 | `glGetString` | opengl32 | 版本/厂商字符串（自检 + 诊断） |
| 2 | `glGetIntegerv` | opengl32 | 引导期自检：`GL_MAX_TEXTURE_SIZE >= 512` |
| 3 | `glGetError` | opengl32 | 错误收敛（§9） |
| 4 | `glEnable` | opengl32 | BLEND / SCISSOR_TEST |
| 5 | `glDisable` | opengl32 | DITHER / MULTISAMPLE / CULL_FACE / DEPTH_TEST / STENCIL_TEST / FRAMEBUFFER_SRGB / COLOR_LOGIC_OP / SAMPLE_ALPHA_TO_COVERAGE / RASTERIZER_DISCARD |
| 6 | `glViewport` | opengl32 | beginFrame |
| 7 | `glScissor` | opengl32 | 每 draw（damage 矩形） |
| 8 | `glDrawArrays` | opengl32 | 每 draw |
| 9 | `glReadPixels` | opengl32 | readRenderTarget |
| 10 | `glPixelStorei` | opengl32 | UNPACK_ROW_LENGTH / UNPACK_ALIGNMENT / PACK_ALIGNMENT |
| 11 | `glBlendFunc` | opengl32 | 预乘混合 `ONE / ONE_MINUS_SRC_ALPHA` |
| 12 | `glGenTextures` | opengl32 | 资源 |
| 13 | `glBindTexture` | opengl32 | 资源 |
| 14 | `glDeleteTextures` | opengl32 | 资源 |
| 15 | `glTexImage2D` | opengl32 | 资源创建（`levels = 1`） |
| 16 | `glTexSubImage2D` | opengl32 | uploadTexture |
| 17 | `glTexParameteri` | opengl32 | MIN/MAG `NEAREST` + 两轴 `CLAMP_TO_EDGE` |
| 18 | `glActiveTexture` | ICD (1.3) | 绑 atlas 到 unit 0 |
| 19 | `glGenBuffers` | ICD (1.5) | VBO |
| 20 | `glBindBuffer` | ICD (1.5) | VBO |
| 21 | `glBufferData` | ICD (1.5) | VBO 创建 + 每段 orphaning |
| 22 | `glBufferSubData` | ICD (1.5) | 每段上传 |
| 23 | `glDeleteBuffers` | ICD (1.5) | VBO |
| 24 | `glGenVertexArrays` | ICD (3.0) | VAO |
| 25 | `glBindVertexArray` | ICD (3.0) | VAO |
| 26 | `glDeleteVertexArrays` | ICD (3.0) | VAO |
| 27 | `glEnableVertexAttribArray` | ICD (2.0) | 属性 0/1/2 |
| 28 | `glVertexAttribPointer` | ICD (2.0) | 属性 0/1/2 |
| 29 | `glCreateShader` | ICD (2.0) | 着色器 |
| 30 | `glShaderSource` | ICD (2.0) | 着色器 |
| 31 | `glCompileShader` | ICD (2.0) | 着色器 |
| 32 | `glGetShaderiv` | ICD (2.0) | 编译结果 |
| 33 | `glGetShaderInfoLog` | ICD (2.0) | 编译日志（进诊断，不进 trace） |
| 34 | `glCreateProgram` | ICD (2.0) | 程序 |
| 35 | `glAttachShader` | ICD (2.0) | 程序 |
| 36 | `glLinkProgram` | ICD (2.0) | 程序 |
| 37 | `glGetProgramiv` | ICD (2.0) | 链接结果 |
| 38 | `glGetProgramInfoLog` | ICD (2.0) | 链接日志 |
| 39 | `glUseProgram` | ICD (2.0) | 每 draw |
| 40 | `glDeleteShader` | ICD (2.0) | 程序（链接后即可删，§6.4） |
| 41 | `glDeleteProgram` | ICD (2.0) | 程序 |
| 42 | `glGetUniformLocation` | ICD (2.0) | `viewportSize` / `atlas` |
| 43 | `glUniform1i` | ICD (2.0) | `atlas` 采样器 → unit 0 |
| 44 | `glUniform2f` | ICD (2.0) | `viewportSize`（beginFrame 每次写） |
| 45 | `glGenFramebuffers` | ICD (3.0) | FBO |
| 46 | `glBindFramebuffer` | ICD (3.0) | FBO |
| 47 | `glFramebufferTexture2D` | ICD (3.0) | 挂 color attachment |
| 48 | `glCheckFramebufferStatus` | ICD (3.0) | 完整性 |
| 49 | `glDeleteFramebuffers` | ICD (3.0) | FBO |
| W1 | `wglGetExtensionsStringARB` | ICD (WGL) | 引导步 5 |
| W2 | `wglCreateContextAttribsARB` | ICD (WGL) | 引导步 6 |

另有 **5 个直接链接 `opengl32`** 的 `wgl*`：`wglGetProcAddress` / `wglCreateContext` / `wglMakeCurrent` / `wglGetCurrentContext` / `wglDeleteContext`（`opengl32.lib` 导出，无需解析）。其中 `wglGetCurrentContext` 是**归属判定**的唯一可靠依据（§7.3、§3.7 `isCurrent()`）。
其他直接链接：`ChoosePixelFormat` / `SetPixelFormat`（gdi32）；`GetDC` / `ReleaseDC` / `RegisterClassExW` / `CreateWindowExW` / `DestroyWindow` / `GetModuleHandleW`（user32）。

**不需要**（明确登记，避免"看着缺"）：

| 未取的入口 | 为什么不需要 |
|-----------|-------------|
| `glClear` / `glClearColor` | 持久目标，**永不清屏**（11 §5.0） |
| `glFlush` / `glFinish` | `glReadPixels` 即同步点（§5.3） |
| `glGenerateMipmap` | NEAREST 无 mip |
| `glDrawBuffers` | FBO 默认 `COLOR_ATTACHMENT0` |
| `glMapBuffer` / `glUnmapBuffer` | 用 orphan + `glBufferSubData`（§8.2） |
| `glBindAttribLocation` | **`layout(location = N)` 是 GLSL 3.30 core 特性**，直接在着色器里钉死位置（§6.4），少一个入口、少一个"必须在 link 之前调用"的顺序约束 |
| `wglSwapBuffers` | 离屏（§1.2） |
| `glGetTexLevelParameteriv` | 不查询纹理级别信息 |

### 4.3 解析规则（顺序不可颠倒）

```cpp
// resolve(): for every "ICD" entry (implemented by glResolveWgl / glResolve in
// ct_gl_loader.cpp)
void* p = wglGetProcAddress(name);
// wglGetProcAddress returns NULL for 1.1 entries (allowed by spec) and may
// return the sentinel values 1/2/3/-1 on some drivers - all must be rejected.
if (!p || p == reinterpret_cast<void*>(1) || p == reinterpret_cast<void*>(2) ||
    p == reinterpret_cast<void*>(3) || p == reinterpret_cast<void*>(-1)) {
    p = GetProcAddress(opengl32Module, name);   // fall back to the DLL export
}
if (!p) { recordMissing(name); return false; }
```

- `opengl32.dll` 句柄：`GetModuleHandleW(L"opengl32.dll")`（已链接则必存在）；调用 `GetModuleHandleW` 失败 → 整体失败；
- **逐个校验非空**；任一缺失 → `create()` 失败并记录**第一个**缺失名（§9.2 的模块级访问器）；
- 不做惰性解析：全部在引导期解析（热路径不做字符串查表）。

### 4.4 `CtGlApi`（声明在 `gl/ct_gl_api.h`）

```cpp
#pragma once
#ifdef CRISP_RHI_OPENGL

// ct_gl_api.h - minimal GL declarations + the entry-point table
// (crisp::rhi::gl). NOTHING from <GL/*> is included here (section 4.1).

namespace crisp::rhi::gl {

/// Minimal GL entry-point table. Member names mirror the GL names on purpose:
/// this struct IS an ABI mirror, so grepping "glDrawArrays" must find both the
/// declaration and the call site. The m_ prefix is waived HERE ONLY; the
/// exemption is registered in docs/style-guide.md section 7 (so the code
/// auditor does not flag it as a [MUST]).
///
/// BOUNDARY: the struct holds POINTERS ONLY. Resolving them is done by free
/// functions in ct_gl_loader.h/cpp (glResolveWgl / glResolve), so the "ABI
/// mirror" exemption cannot be stretched to cover behaviour.
struct CtGlApi {
    PFN_glGetString glGetString = nullptr;
    // ... (49 GL entries in section 4.2 order)
    PFN_wglGetExtensionsStringARB wglGetExtensionsStringARB = nullptr;
    PFN_wglCreateContextAttribsARB wglCreateContextAttribsARB = nullptr;

    /// True when every pointer above was resolved by a successful resolve.
    bool complete() const noexcept;
};

} // namespace crisp::rhi::gl
#endif // CRISP_RHI_OPENGL
```

### 4.5 解析 + 模块级诊断（`gl/ct_gl_loader.h`）

```cpp
#pragma once
#ifdef CRISP_RHI_OPENGL

// ct_gl_loader.h - entry-point resolution and bootstrap diagnostics
// (crisp::rhi::gl). Free functions on purpose: see the BOUNDARY note in 4.4.

namespace crisp::rhi::gl {

struct CtGlApi;   ///< ct_gl_api.h

/// Resolve the 2 WGL extension entries. Requires a TEMPORARY current context
/// (bootstrap step 5). On failure returns false, records the first missing
/// name in the module-level diagnostics and leaves `api` untouched.
bool glResolveWgl(CtGlApi& api, void* opengl32Module) noexcept;

/// Resolve the 49 GL entries. Requires a current 3.3 core context (step 8).
/// Same failure reporting as glResolveWgl().
bool glResolve(CtGlApi& api, void* opengl32Module) noexcept;

// --- bootstrap diagnostics ------------------------------------------------
// Module-level because a FAILED create() has no device object to query
// (review P2-5). Written only during bootstrap; read best-effort afterwards.

/// First unresolved entry name of the last bootstrap, or nullptr.
const char* bootDiagMissingEntry() noexcept;
/// Last GLSL compile / program link log of the last bootstrap, or nullptr.
const char* bootDiagShaderLog() noexcept;
/// Clean baseline for tests (also used before each bootstrap).
void bootDiagClear() noexcept;

} // namespace crisp::rhi::gl
#endif // CRISP_RHI_OPENGL
```

- 写入点：步 5 / 步 8 的 `glResolve*`，以及步 9 的着色器编译/链接失败；
- 读取点：**测试**与 `create()` 失败后的**调用方**（用于日志）——因此**不**叫 `...ForTest`；
- 生命周期：进程内静态字符数组，下一次引导覆盖（不分配）。

---

## 5. `CtRenderDevice` 逐方法契约

### 5.1 通用规则

| 规则 | 内容 |
|------|------|
| 线程 | **每个**公开入口先 `m_affinity.assertSameThread()`，失败返回 `kNotInitialized`（`draw` / `detachSurface` 为 `void`：直接 return）。归属由线程亲和决定；**current 由每个入口内的 `m_ctx.ensureCurrent()` 保证**（§3.4b I2），两者不可混为一谈 |
| 帧严格性 | `beginFrame` 成功后 `inFrame = true`；`draw` / `uploadVertices` 要求 `inFrame`，否则 `kNotInitialized`；重入 `beginFrame` → `kResourceLimit`（与 D3D11 一致） |
| 类型校验 | 外部资源先 `dynamic_cast` 到本设备 wrapper（`CtGlTexture` / `CtGlBuffer` / `CtGlPipeline`），失败 → `kUnsupportedFormat`；再校验**归属**（`owner() == this`），失败 → `kResourceLimit`（§7.4） |
| 异常 | 全 `noexcept`；分配一律 `new (std::nothrow)`，失败 → `kOutOfDeviceMemory`。**唯一例外**：`create()` 里的存活令牌（`std::make_shared<bool>`，无 nothrow 形式）用 `try/catch` 转成 `kOutOfDeviceMemory`（§3.6b） |
| 错误检测 | 资源创建（非热路径）**尾部查一次** `glGetError`，所以 `kOutOfDeviceMemory` 可达；热路径只在 `endFrame` 查（§9.1） |

### 5.2 方法表

| 方法 | 行为 | 错误码 |
|------|------|--------|
| `api()` | 恒 `CtRhiApi::kOpenGL` | — |
| `supports(f)` | `kNone` → true；`kTextureReadback` → true；`kMsaa` → false | — |
| `attachSurface(h)` | `h.native == nullptr` → **`kSurfaceNotAttached`**（与 D3D11 逐字对齐：绑定"空"是错误）；**非空 → `kUnsupportedOperation`**（RHI4 无窗口，§1.2） | 见左 |
| `detachSurface()` | `void`：离屏无窗口状态可清，no-op（仍断言线程） | — |
| `resizeTarget(w,h)` | 离屏：记录新尺寸；丢弃 `lastTarget`（读回缓冲**容量保留**，§15 #2）；**不重建 FBO**（FBO 无尺寸状态） | `w<=0\|\|h<=0` → `kTargetSizeInvalid` |
| `createTexture(d,err)` | `glGenTextures` + `glTexImage2D`（内部格式 `kRgba8Unorm`→`GL_RGBA8`、`kR8Unorm`→`GL_R8`，`levels = 1`）；**MIN/MAG 均 `GL_NEAREST`** + 两轴 `GL_CLAMP_TO_EDGE`（MIN 必须显式设，§6.3）；`renderTarget` 仅记录标志（附件在 `beginFrame` 才挂）；**创建前校验 `max(w,h) <= GL_MAX_TEXTURE_SIZE`**（超限 → `kResourceLimit`）；尾部查 `glGetError` | `d.width<=0\|\|d.height<=0` → `kTargetSizeInvalid`；**`kR8Unorm` + `renderTarget` → `kUnsupportedFormat`**（E11）；超过 `GL_MAX_TEXTURE_SIZE` → `kResourceLimit`；其余 GL 错误 **按 §9.1 映射表**（`GL_OUT_OF_MEMORY` → `kOutOfDeviceMemory` 等） |
| `createBuffer(d,err)` | `glGenBuffers` + `glBufferData(size, nullptr, dynamic ? GL_STREAM_DRAW : GL_STATIC_DRAW)`（本后端自身不用，为接口对等而实现）；尾部查 `glGetError` | 其余 GL 错误 **按 §9.1 映射表**。**与 D3D11 的差异**：D3D11 对 `sizeBytes == 0` 直落 `kOutOfDeviceMemory`，GL 允许 0 字节缓冲（见 §2 E16） |
| `createPipeline(d,err)` | **值对象**：`{program（共享内建 program）, textured, blend, scissorEnabled}`；**不创建任何 GL 对象**（§7.1）。`blend` / `scissorEnabled` **只被记录、不被 `draw` 使用**（E17：与 D3D11/Ref 一致地忽略） | **格式规则逐字照搬 D3D11**：`d.colorFormat != kRgba8Unorm && !d.sampleTexture` → `kUnsupportedFormat`。**与 D3D11 的差异**：D3D11 还会因着色器编译 / InputLayout 创建失败返回 `kDeviceCreationFailed`；GL 的管线是值对象，不编译任何东西（E16） |
| `beginFrame(target)` | `target == nullptr` → `kResourceLimit`；`owner() != this` 或非 renderTarget → `kResourceLimit`；`glBindFramebuffer` + `glFramebufferTexture2D` + `glCheckFramebufferStatus`；`glViewport(0,0,w,h)`；写两个 program 的 `viewportSize` uniform；`glBindVertexArray(m_streamVao)`；**不清屏** | FBO 不完整 → `kResourceLimit` |
| `uploadVertices(v,n)` | 校验 `v && n>0 && n<=kMaxVertices && inFrame`；`glBindBuffer` + orphaning + `glBufferSubData(0, n*20, v)` | 参数越界 → `kResourceLimit`；未在帧内 → `kNotInitialized` |
| `uploadTexture(tex,region,px,bpr)` | 越界检查（同 D3D11）；格式映射 `kRgba8Unorm`→`GL_RGBA`（bpp 4）、`kR8Unorm`→`GL_RED`（bpp 1）；`glPixelStorei(GL_UNPACK_ROW_LENGTH, bpr/bpp)` → `glTexSubImage2D` → 复位 0 | `dynamic_cast<CtGlTexture*>(&tex)` 失败 → `kUnsupportedFormat`；**`pixels == nullptr`** → `kUnsupportedFormat`；**`owner() != this` → `kResourceLimit`**（§7.4）；区域越界 → `kResourceLimit`；**`bpr % bpp != 0` → `kUnsupportedFormat`**；**`bpr/bpp < region.width` → `kResourceLimit`**（行不足以容纳一行像素，否则静默错图）。**后两条是 D3D11 没有的额外校验**（§2 E14） |
| `draw(cmds,n)` | 逐 cmd，**四个跳过条件 + 两条行为说明**：① `dynamic_cast` 管线失败；② `pipeline->textured()` 而 `cmd.texture == nullptr`（与 D3D11 同）；③ 有纹理时 `dynamic_cast<const CtGlTexture*>` 失败**或** `owner() != this`（**先转型再取 owner**，顺序不可颠倒）；④ **退化 scissor**（`w <= 0 \|\| h <= 0`，与 D3D11 的 `r<=l\|\|b<=t` 同；**必须先于 `glScissor` 判断**）。以上四条一律 `continue`。其余：`glUseProgram`；`glScissor(cmd.scissor)`；`glBindVertexArray` + `glDrawArrays(GL_TRIANGLES, firstVertex, vertexCount)`；textured → `glActiveTexture(GL_TEXTURE0)` + bind + 采样器 uniform。**行为说明**：(a) **忽略** `CtRhiPipelineDesc::blend` 与 `scissorEnabled`——混合与 scissor 均常开（E17）；(b) solid 管线**不绑纹理**（solid program 无 sampler，unit 0 残留绑定不参与输出；纹理删除时 GL 自动解绑，无悬挂） | `void`：非法项跳过（与 D3D11 的 `continue` 对齐）。**跨设备纹理不得绑定**——绑定别的 context 的 GL name 是 UB |
| `endFrame()` | `inFrame=false`；`glBindFramebuffer(0)`；查 `glGetError` 记录 `m_lastGlError`（§9.1） | 未在帧内 → `kNotInitialized`；有 GL 错误且 `enableDebugLayer` → **按 §9.1 映射表**取值（不再统一返回 `kResourceLimit`） |
| `blitColorTargetToBackbuffer(hint)` | 离屏：**`kOk` no-op**（目标即图像，同 D3D11 未绑窗口） | — |
| `present()` | 离屏：**`kOk` no-op**（唯一 Present 点契约仍成立：这里就是"无需 present"） | — |
| `readRenderTarget(out)` | 要求 `lastTarget` 有效且尺寸 > 0；确保暂存容量（**只用 `new (std::nothrow)`**，§8.3）；`glBindFramebuffer` + attach `lastTarget` + `glPixelStorei(GL_PACK_ALIGNMENT, 1)` + `glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE, m_readback)`；填 `out`（`w`/`h` 取自 `lastTarget->desc()`） | 无帧/无目标 → `kReadbackUnsupported`；**暂存分配失败 → `kOutOfDeviceMemory`**（可达，§8.3） |

**错误码的唯一来源是 §9.1 的映射表**：上表"错误码"列只写"该入口自有校验"的结果；凡涉及 GL 错误的，一律引用 §9.1，不在两处各写一套（rev.2 曾在 §5.2 写 `kDeviceCreationFailed`、§9.1 写 `kResourceLimit`，同一错误有两个答案）。

**为什么 `blit`/`present` 返回 `kOk` 而不是错误**：`CtBackingStore` 依据 `present()` 的返回值决定是否清 damage（11 §5.1 的 J2 契约）。离屏设备的语义是"目标即图像，present 无事可做且必然成功"——返回错误会让上层错误地保留 damage。D3D11 在未绑窗口时也是 `kOk`，此处逐字对齐。

### 5.3 同步策略

| 问题 | 裁决 |
|------|------|
| 什么时候等 GPU | **只在 `readRenderTarget`**：`glReadPixels` 自身阻塞到像素可取；不额外 `glFinish` |
| `endFrame` 要不要 `glFlush` | **不要**。`glFlush` 在 Windows ICD 上不保证任何可观测效果，只是噪声 |
| 帧间可见性 | 不需要 fence：FBO 目标在下一帧 `beginFrame` 重新 attach，同一 context 同一线程，GL 的隐式顺序保证成立 |

### 5.4 `CtRenderDeviceGl` 公开声明（`gl/ct_render_device_gl.h`）

```cpp
#pragma once
#ifdef CRISP_RHI_OPENGL

#include <cstddef>
#include <cstdint>
#include <memory>

#include "ct_render_device.h"
#include "event/ct_thread_affinity.h"
#include "gl/ct_gl_api.h"
#include "gl/ct_gl_context.h"

namespace crisp::rhi {

class CtGlTexture;
class CtGlBuffer;
class CtGlPipeline;

/// OpenGL >= 3.3 core OFF-SCREEN implementation of CtRenderDevice (RHI4).
/// No window, no swap chain: attachSurface(non-null) is refused with
/// kUnsupportedOperation and present() is a successful no-op.
///
/// INVARIANT I1 (section 3.4b): at most ONE live GL device per thread.
/// A second create() on the same thread returns nullptr + kResourceLimit.
///
/// Framing: the color target PERSISTS across frames (no per-frame clear) and
/// a flush only touches the damage rect, exactly like the D3D11 backend
/// (11 section 5.0).
///
/// DESTRUCTION ORDER is guaranteed by MEMBER ORDER (section 3.5): members are
/// destroyed in REVERSE declaration order, so `m_ctx` MUST be declared BEFORE
/// `m_impl` so that it is destroyed AFTER it - the context has to outlive the
/// GL objects that ~CtRenderDeviceGl deletes with it.
class CtRenderDeviceGl final : public CtRenderDevice {
public:
    /// Bootstrap steps 1-9 (section 3.2). On failure returns nullptr, sets
    /// `err`, leaves NO window/DC/context behind (section 3.6) and records the
    /// first missing entry in the module-level diagnostics (section 4.5).
    ///
    /// INVARIANT I1: refuses with kResourceLimit when this thread already owns
    /// a live GL device (section 3.4b).
    static std::unique_ptr<CtRenderDeviceGl> create(
        const CtRhiDeviceDesc& desc, CtRhiError& err) noexcept;

    /// Section 3.5 steps 1-3, each a NO-OP when the corresponding state is
    /// absent (section 3.6b): ensureCurrent() -> destroyGlObjects() ->
    /// *m_alive = false. Steps 4-5 are then performed by ~CtGlContext.
    /// Safe on an "empty shell" (m_impl == nullptr, m_ctx invalid).
    ~CtRenderDeviceGl() override;

    CtRenderDeviceGl(const CtRenderDeviceGl&) = delete;
    CtRenderDeviceGl& operator=(const CtRenderDeviceGl&) = delete;

    // --- CtRenderDevice ---
    CtRhiApi api() const noexcept override { return CtRhiApi::kOpenGL; }
    bool supports(CtRhiFeature f) const noexcept override;

    CtRhiError attachSurface(const CtRhiSurfaceHandle& h) noexcept override;
    void detachSurface() noexcept override;
    CtRhiError resizeTarget(int w, int h) noexcept override;

    std::unique_ptr<CtRhiTexture> createTexture(const CtRhiTextureDesc& d,
                                                CtRhiError& err) noexcept override;
    std::unique_ptr<CtRhiBuffer> createBuffer(const CtRhiBufferDesc& d,
                                              CtRhiError& err) noexcept override;
    std::unique_ptr<CtRhiPipeline> createPipeline(const CtRhiPipelineDesc& d,
                                                  CtRhiError& err) noexcept override;

    CtRhiError beginFrame(CtRhiTexture* colorTarget) noexcept override;
    CtRhiError uploadVertices(const CtRhiVertex* verts,
                              std::uint32_t count) noexcept override;
    CtRhiError uploadTexture(CtRhiTexture& tex, const CtRhiRect& region,
                             const void* pixels, std::size_t bytesPerRow) noexcept override;
    void draw(const CtRhiDrawCmd* cmds, std::size_t count) noexcept override;
    CtRhiError endFrame() noexcept override;
    CtRhiError blitColorTargetToBackbuffer(const CtRhiRect& dirtyHint) noexcept override;
    CtRhiError present() noexcept override;
    CtRhiError readRenderTarget(CtRhiReadback& out) noexcept override;

    // --- diagnostics (NOT part of CtRenderDevice) -------------------------
    bool valid() const noexcept;                       ///< context + programs live
    unsigned lastGlErrorForTest() const noexcept;      ///< raw GL enum, 0 = none
    const char* versionStringForTest() const noexcept; ///< glGetString(GL_VERSION)

    /// Number of live GL devices owned by THIS thread (invariant I1).
    /// PUBLIC because tests/rhi/test_rhi_gl.cpp asserts it after a rolled-back
    /// create() (case 23) and after a same-thread second create() (case 24).
    /// Returns 0 when this thread owns none.
    ///
    /// TIMING (mandatory): the counter is incremented only on the SUCCESS path,
    /// right before create() returns the device, and decremented ONLY when this
    /// device actually registered itself (guard with a per-device
    /// `bool m_registered`). A scope guard must ensure that any
    /// `return nullptr` leaves the counter untouched - otherwise a failed
    /// bootstrap would make the thread refuse every later device.
    /// An "empty shell" never registered, so its destructor MUST NOT decrement.
    static int liveDeviceCountForTest() noexcept;

private:
    struct Impl; ///< keeps GL state out of this header (private: not API)

    /// Builds an "empty shell": `impl` may be nullptr and `m_ctx` may be
    /// invalid (section 3.6b step 3). create() then runs the bootstrap on this
    /// object in place - CtGlContext is neither copyable nor movable, so the
    /// device MUST be constructed first and filled in afterwards.
    CtRenderDeviceGl(std::unique_ptr<Impl> impl,
                     std::shared_ptr<bool> alive) noexcept;

    crisp::event::CtThreadAffinity m_affinity;
    /// Flipped false in ~CtRenderDeviceGl AFTER the GL objects are deleted and
    /// BEFORE the context goes away (section 3.5 step 3), so resources that
    /// outlive the device skip their glDelete* (section 7.2).
    std::shared_ptr<bool> m_alive;
    /// Owns window/DC/context. DECLARED FIRST so it is destroyed LAST: members
    /// die in reverse declaration order, and the context must outlive the GL
    /// objects deleted in ~CtRenderDeviceGl (section 3.5).
    gl::CtGlContext m_ctx;
    /// Owns the GL objects (VAO/VBO/FBO/programs) plus CPU-side state. Its
    /// destructor frees MEMORY ONLY and never calls GL (section 3.5).
    std::unique_ptr<Impl> m_impl;
};

} // namespace crisp::rhi
#endif // CRISP_RHI_OPENGL
```

---

## 6. 像素一致契约（GL vs Ref）

### 6.1 坐标系：投影取反号，一次消掉两个转换点

几何事实：

- GL 窗口坐标 y **向上**，`(0,0)` 在**左下**；FBO 纹理的 texel 行 0 = 窗口 y = 0；
- UI / Ref / D3D 的 y **向下**，图像行 0 = **顶部**。

**两种写法**（必须选对）：

| 写法 | 顶点着色器 | UI y=0 落在 | `glReadPixels` 首行是 | 需要额外翻转？ |
|------|-----------|-------------|------------------------|----------------|
| A. 照抄 D3D11 | `ndc.y = 1 - 2*y/h` | GL 窗口 y=h（顶） | 图像**底部** | **是**：scissor 换算 + 读回行翻转 |
| **B.（定案）** | `ndc.y = 2*y/h - 1` | GL 窗口 y=0（底） | 图像**顶部** | **否** |

推导（写法 B）：`window_y = (ndc.y + 1)/2 * h = y` → **UI y ≡ GL 窗口 y**，且 `glReadPixels(0,0,w,h)` 的首行（窗口 y = 0）正是 UI 顶部行。

因此：

- `glScissor(rect.x, rect.y, rect.w, rect.h)` **直接使用** `CtRhiDrawCmd::scissor`，无需 `targetH - (y+h)` 换算——整幅画面在窗口坐标里是镜像的，scissor 也跟着镜像，两者始终对齐；
- 读回缓冲**行序与 Ref/D3D11 完全一致**，无需翻转。

**必须登记的残留代价**：写法 B 下**整幅图像在 GL 窗口坐标中是垂直镜像的**（UI 顶部画在窗口底部）。离屏读回完全正确，因为 `glReadPixels` 从窗口 y = 0 起按行枚举，恰好把镜像翻回来——这正是"一次消掉两个转换点"的机理。但这意味着 **RHI5 若把本 FBO 直接呈到窗口，必须先翻转一次**（或在 present 用一条带 `1-v` 的全屏 quad）。这条留给 RHI5 显式处理，**不在本里程碑埋隐性假设**。

### 6.2 顶点与纹理坐标

| 项 | 定案 |
|----|------|
| 顶点格式 | 沿用 `CtRhiVertex`（20 B：`x,y,u,v` float + `rgba` uint32，**已预乘**） |
| 属性布局 | loc 0 = `vec2` position（offset 0）、loc 1 = `vec2` uv（offset 8）、loc 2 = `vec4` color（offset 16，`GL_UNSIGNED_BYTE` + `normalized = 1`） |
| stride | 20 |
| **属性位置来源** | **着色器里的 `layout(location = 0/1/2)`**（GLSL 3.30 core），**不依赖驱动分配**；因此不需要 `glBindAttribLocation`（§4.2） |
| UV 方向 | atlas / 纹理上传均以行 0 为**顶**，与 v=0 对应；GL 纹理 v=0 = 首先上传的行 → 与 D3D11/Ref 天然一致 |
| 绕序 | `glDisable(GL_CULL_FACE)`（四边形两个三角形的绕序不作保证） |
| 采样 | MIN/MAG 均 `GL_NEAREST` + `GL_CLAMP_TO_EDGE`（R8 与 RGBA8 同）；**MIN 必须显式设**（§6.3 的默认值陷阱） |

### 6.3 状态基线（每一条都是像素一致的必要条件）

**设置时机（明确，不留二选一）**：

| 时机 | 设置什么 | 为什么 |
|------|----------|--------|
| 设备创建（步 9）**一次** | 全部"常量"状态：`GL_DITHER` / `GL_MULTISAMPLE` / `GL_FRAMEBUFFER_SRGB` / `GL_CULL_FACE` / `GL_DEPTH_TEST` / `GL_STENCIL_TEST` / `GL_COLOR_LOGIC_OP` / `GL_SAMPLE_ALPHA_TO_COVERAGE` / `GL_RASTERIZER_DISCARD` 全 `glDisable`；**`glEnable(GL_SCISSOR_TEST)` + `glEnable(GL_BLEND)`**；`GL_UNPACK_ALIGNMENT` / `GL_PACK_ALIGNMENT` = `1`；`glBlendFunc(ONE, ONE_MINUS_SRC_ALPHA)`；采样器 uniform = 0 | 这些状态**在设备存活期内不变**，一次设置即可，热路径零成本 |
| `beginFrame` | `glViewport`、`viewportSize` uniform、`glBindVertexArray` | 随目标尺寸与帧变化 |
| 每次 `draw` | 只更新 `glScissor(cmd.scissor)`（scissor/blend 在创建期已常开，draw 不切换它们，E17） | 状态基线只管"跨帧不变的 GL 状态"；per-draw 的 `glUseProgram` / VAO / 纹理绑定 / `glDrawArrays` 见 §5.2 |
| 每次 `uploadTexture` | `GL_UNPACK_ROW_LENGTH` 设后复位 0 | 零拷贝行距（E10） |

**逐条基线**：

| 状态 | 值 | 为什么必须显式设置 |
|------|----|-------------------|
| `GL_DITHER` | `glDisable` | GL 默认**开启**。float→UNORM8 时允许抖动，可能让输出在 1 LSB 上偏离 Ref |
| `GL_MULTISAMPLE` | `glDisable` | 3.3 core 里**初始值 TRUE**；无 MSAA 附件时无效果，但保留它会掩盖"误开 MSAA"的配置错误 |
| `GL_FRAMEBUFFER_SRGB` | `glDisable` | 默认 FALSE，**但一旦泄漏为 TRUE** 就会做线性→sRGB 转换，直接毁掉逐像素一致（11 RHI-D12） |
| `GL_DEPTH_TEST` / `GL_STENCIL_TEST` | `glDisable` | FBO 无深度/模板附件，但保留状态会让行为依赖驱动 |
| `GL_CULL_FACE` | `glDisable` | 见 §6.2 |
| `GL_COLOR_LOGIC_OP` | `glDisable` | 一旦开启会替换混合方程，输出与 Ref 完全无关 |
| `GL_SAMPLE_ALPHA_TO_COVERAGE` | `glDisable` | 会把 alpha 变成覆盖掩码，静默产生部分覆盖 |
| `GL_RASTERIZER_DISCARD` | `glDisable` | 开启时几何被丢弃，`glReadPixels` 读到的是旧内容（表现为"什么都没画"） |
| `GL_SCISSOR_TEST` | **常开**（设备创建时 `glEnable` 一次）；每次 draw 只更新 `glScissor` | 11 §5.3：scissor = 整帧 damage 常量。**不读 `scissorEnabled`**（E17：该字段被所有后端忽略）。常开也避免了"忘记 disable 导致下一条 cmd 沿用旧 scissor"的整类 bug |
| `GL_BLEND` + `glBlendFunc(ONE, ONE_MINUS_SRC_ALPHA)` | **常开**（设备创建时 `glEnable` + `glBlendFunc` 一次） | 预乘不变量（11 RHI-D6）。**不读管线的 `blend`**（E17：D3D11 在 `beginFrame` 一次性 `OMSetBlendState` 且 `BlendEnable` 恒定）。`alpha == 255` 时结果恒等于源色，故 G1 与混合无耦合 |
| `GL_UNPACK_ALIGNMENT` / `GL_PACK_ALIGNMENT` | `1` | 默认 **4**，会让"行字节数非 4 倍数"的传输按补齐全宽。R8 上传（bpp 1、宽度任意）必受影响；RGBA8 与读回按 4 对齐天然安全，统一设 1 是**消除隐式假设** |
| `GL_UNPACK_ROW_LENGTH` | 上传期设为 `bpr/bpp`，之后复位 0 | 零拷贝处理 atlas 的 64 B 行距（E10，用例 7 覆盖） |
| 采样器 uniform | `glUniform1i(atlasLoc, 0)` + `glActiveTexture(GL_TEXTURE0)` | GLSL 330 不支持用 `layout(binding=...)` 给采样器指定 unit（那是 4.2 起的 `layout(binding)` 用法）；不设则采样 unit 0 之外 → 全黑 |
| **`GL_TEXTURE_MIN_FILTER`（每纹理）** | `GL_NEAREST`（创建时显式设置） | **默认值是 `GL_NEAREST_MIPMAP_LINEAR`**。单层纹理（`glTexImage2D` 只给 level 0）在该默认下被判定为**不完整**，采样恒为 `(0,0,0,1)` → 整屏黑。这也是与 D3D11（`MaxLOD` 默认放开）行为不同的点 |

### 6.4 GLSL 契约（`#version 330 core`，两条 program）

**属性位置用 `layout(location = N)` 钉死**——不依赖驱动分配，也不需要 `glBindAttribLocation`。

| program | 顶点着色器（要点） | 片元着色器（要点） |
|---------|-------------------|-------------------|
| solid | `layout(location=0) in vec2 aPos; layout(location=1) in vec2 aUv; layout(location=2) in vec4 aColor;` → `gl_Position = vec4(2.0*aPos.x/viewportSize.x - 1.0, 2.0*aPos.y/viewportSize.y - 1.0, 0.0, 1.0);` 输出 `vColor = aColor` | `outColor = vColor` |
| glyph | 同上 + `out vec2 vUv` | `float cov = texture(atlas, vUv).r;` **必须取 `.r`**（R8 采样返回 `(r,0,0,1)`，取 `.a` 恒为 1.0 → 画成实心块，E9）；`outColor = vec4(vColor.rgb*cov, vColor.a*cov)` |

| 项 | 契约 |
|----|------|
| uniform | `uniform vec2 viewportSize;`（两条 program 都有）；glyph 另有 `uniform sampler2D atlas;` |
| 编译/链接失败 | → `kDeviceCreationFailed`；`glGetShaderInfoLog` / `glGetProgramInfoLog` 写入 §4.5 的 `bootDiagShaderLog()` |
| 链接后 | `glDeleteShader` 两个 shader（program 已自持编译产物），减少对象数 |
| 源码形式 | `constexpr char[]` 内嵌，**不读文件**（无路径/IO 依赖，符合"无代码生成"原则） |

### 6.5 已知差异（不在 G1 范围，逐条登记）

| 差异 | 说明 | 状态 |
|------|------|------|
| `alpha < 255` | Ref **无混合**（直接覆盖），GL 走预乘混合 | 11 RHI-D13 既有语义扩展，不参与 G1 |
| 文本 | 基线不同源（atlas vs 8×16 实心块） | 11 §1.3；atlas 由 `rhi_tests` 独立验收 |
| 三角形边界共享对角线 | 两三角形按 top-left 规则划分，并集与 Ref 一致（与 D3D11 同一论证） | RHI2 已实证 |
| 驱动侧光栅化舍入 | 整数坐标 + 无 MSAA + NEAREST + 无抖动后不存在可观测差异 | RHI2 已实证；RHI4 用同一用例复验 |
| `CtRhiPipelineDesc::blend` / `scissorEnabled` | **三端都忽略这两个字段**（E17），因此它们**不构成** GL-vs-Ref 差异；登记在此只为避免误读 | 非差异（一致性说明） |

---

## 7. 资源与所有权

### 7.1 wrapper 类（私有头 `gl/ct_gl_resources.h`；`gl/ct_render_device_gl.h` 只前置声明它们）

```cpp
#pragma once
#ifdef CRISP_RHI_OPENGL

#include <cstdint>
#include <memory>

#include "ct_render_device.h"   // CtRhiTexture / CtRhiBuffer / CtRhiPipeline
#include "gl/ct_gl_api.h"       // CtGlApi

namespace crisp::rhi {

class CtRenderDeviceGl;                  ///< forward: identity only (never deref)
namespace gl { class CtGlContext; }      ///< forward: isCurrent() query only
                                         ///< (ct_gl_resources.cpp must include
                                         ///<  gl/ct_gl_context.h)

/// Shared liveness token: one allocation at device creation, held by the
/// device and by every resource it creates. The device flips it to false
/// BEFORE it deletes its GL context (section 3.5). This is NOT ownership of a
/// resource - it is a lifetime ANNOUNCEMENT, exactly what a resource needs to
/// answer "is my context still alive?" without dereferencing a destroyed device.
using CtGlAliveToken = std::shared_ptr<bool>;

/// GL texture. Owned by the CALLER (unique_ptr from createTexture), like every
/// other backend (11 RHI-D8).
class CtGlTexture final : public CtRhiTexture {
public:
    /// `ctx` is the device's context, borrowed: it answers "am I current?".
    CtGlTexture(const CtRhiTextureDesc& d, std::uint32_t name,
                const CtGlApi* api, CtGlAliveToken alive,
                const gl::CtGlContext* ctx,
                const CtRenderDeviceGl* owner) noexcept;
    /// Deletes the GL name ONLY when the device is alive AND ITS context is the
    /// one currently bound (section 7.3); otherwise it degrades to a no-op.
    ~CtGlTexture() override;

    const CtRhiTextureDesc& desc() const noexcept override;
    std::uint32_t name() const noexcept { return m_name; }
    /// Identity ONLY (never dereferenced): lets the device reject a texture
    /// created by another context (section 7.4).
    const CtRenderDeviceGl* owner() const noexcept { return m_owner; }

private:
    CtRhiTextureDesc m_desc;
    std::uint32_t m_name = 0;
    const CtGlApi* m_api = nullptr;         ///< valid only while *m_alive is true
    CtGlAliveToken m_alive;
    const gl::CtGlContext* m_ctx = nullptr;  ///< borrowed; never owned
    const CtRenderDeviceGl* m_owner = nullptr;
};
/// GL buffer. Same shape and same destruction rules as CtGlTexture.
class CtGlBuffer final : public CtRhiBuffer {
public:
    CtGlBuffer(const CtRhiBufferDesc& d, std::uint32_t name,
               const CtGlApi* api, CtGlAliveToken alive,
               const gl::CtGlContext* ctx,
               const CtRenderDeviceGl* owner) noexcept;
    ~CtGlBuffer() override;

    const CtRhiBufferDesc& desc() const noexcept override;
    std::uint32_t name() const noexcept { return m_name; }

private:
    CtRhiBufferDesc m_desc;
    std::uint32_t m_name = 0;
    const CtGlApi* m_api = nullptr;
    CtGlAliveToken m_alive;
    const gl::CtGlContext* m_ctx = nullptr;
    const CtRenderDeviceGl* m_owner = nullptr;
};

/// GL pipeline is a VALUE object: it holds NO GL object (the two programs
/// belong to the device), so it needs neither an api nor a token. It stores no
/// CtRhiPipelineDesc because CtRhiPipeline exposes no desc() accessor.
///
/// `blendEnabled()` / `scissorEnabled()` exist ONLY so a test can assert that
/// createPipeline recorded what it was given; draw() never consults them
/// (E17: all backends ignore these fields).
class CtGlPipeline final : public CtRhiPipeline {
public:
    CtGlPipeline(std::uint32_t program, bool textured, bool blend,
                 bool scissor) noexcept;
    std::uint32_t program() const noexcept { return m_program; }
    bool textured() const noexcept { return m_textured; }
    bool blendEnabled() const noexcept { return m_blend; }
    bool scissorEnabled() const noexcept { return m_scissor; }

private:
    std::uint32_t m_program = 0;
    bool m_textured = false;
    bool m_blend = false;
    bool m_scissor = false;
};

} // namespace crisp::rhi
#endif // CRISP_RHI_OPENGL
```

> **rev.2 的缺陷（rev.3 修正）**：曾用 `std::thread::id m_ownerThread` 判线程——那只证明"在同一个线程"，**不证明"本设备 context 是 current"**（同线程另一个设备可能已把它的 context 设为 current，见 §3.4b I1/I3）。现在改为持有 `const CtGlContext*` 并调 `isCurrent()`，即 `wglGetCurrentContext() == m_coreCtx`。这同时消掉了 `<thread>` 依赖。

### 7.2 存活令牌（资源先于设备销毁的**可测**契约）

契约：**资源必须先于创建它的设备销毁**（11 RHI-D8 的固有要求）。GL 上违约的后果比 D3D11 更严重——对已销毁的 context 调 `glDeleteTextures` 是未定义行为（可能直接崩溃），而 D3D11 只是 `Release` 一个 COM 计数。

**方案：共享存活令牌**（`std::shared_ptr<bool>`，见 7.1）

- 设备在 `create()` 中建令牌，自己持有副本并复制给每个资源；
- 设备析构：按 **§3.5** 删 GL 对象 → **`*token = false`** → 解绑 → 删 context → 释放自身副本；
- 资源析构：`if (m_alive && *m_alive && m_ctx->isCurrent()) m_api->glDeleteTextures(1, &m_name);` 否则**跳过删除**；
- 资源持 `const CtGlApi*`：只在令牌为真时解引用，此时设备与其 api 表必然存活。

**为什么令牌不是设备指针**：若资源只存 `CtRenderDeviceGl*`，析构时读 `device->alive()` 就是在读一个已析构对象（UB）。令牌是独立对象，**生命周期由 shared_ptr 保证覆盖所有引用者**。

**为什么不能用 `shared_ptr<CtRenderDeviceGl>`**：那会让设备活到最后一个资源被删为止——设备析构就**不再**意味着 GL 资源被释放，与 §3.5 冲突，并且会悄悄掩盖违约。

**代价**：违约时泄漏一个驱动对象（而不是崩溃）。这是**可观测**的降级，不是静默正确。

### 7.3 资源析构的线程 / current-context 前提（**强制**）

存活令牌只解决"设备先死"，**不解决"另一个 context 是 current"**：

| 前提 | 状态 | 行为 |
|------|------|------|
| 设备存活 **且 `ctx.isCurrent()`** | ✅ 唯一受支持路径 | 正常 `glDelete*` |
| 设备已析构（令牌为 false） | 违约但安全 | 跳过删除（§7.2） |
| 设备存活但**本 context 不是 current**（别的线程，或同线程另一个设备） | 违约 | **跳过删除**：无 current context 时 `glDelete*` 是无效调用；current 是别的 context 时是跨 context 操作——两者都是要消除的 UB。Debug 下额外 `assert` |

实现：资源构造时拿 `const gl::CtGlContext*`（借用），析构里 `if (m_alive && *m_alive && m_ctx->isCurrent())` 才删。

**为什么不用 `std::thread::id`**：它只证明"同一线程"，**不证明"本设备 context 是 current"**。同线程存在第二个设备时（只在测试的独立线程场景才合法，见 §3.4b I1），后者已把它的 context 设为 current，此时按 `thread::id` 判断会**通过检查却执行跨 context 删除**——正是要消除的 UB。`wglGetCurrentContext()` 与 `m_coreCtx` 的等值比较才是唯一可靠判据（`wglGetCurrentContext` 因此成为第 5 个直接链接的 `wgl*`，§4.2）。

**契约文本**：`CtRenderDeviceGl` 的 `createTexture` / `createBuffer` / `createPipeline` 的返回值**必须在设备线程、设备存活、且本设备 context current 时释放**。这与 D3D11 的"COM 对象在设备存活期释放"同形，只是 GL 的判据更严格（多了 context 一维），所以做了令牌 + current 双保险。

### 7.4 归属校验与所有权总表

**不共享**：两个 GL 设备之间不共享 GL 对象（各自私有 context）。设备方法收到外部资源时：

1. `dynamic_cast` 到 `CtGlTexture`（证明"是 GL 纹理"）；
2. **再比较 `owner() != this`**（证明"是**本设备**的纹理"）→ `kResourceLimit`。

比较发生在设备成员函数内部，此时 `this` 必然存活，因此读资源的 `m_owner` 裸指针是安全的（**只比较，绝不解引用**）。

> `dynamic_cast` 只证明类型对，不证明归属：A 设备的纹理交给 B 设备会把属于别的 context 的 GL name 绑进 B 的 FBO，结果是 **UB 而不是错误码**。这是 GL 后端特有的、D3D11 上不存在的陷阱（D3D11 的 RTV 是 COM 指针，跨设备使用会被驱动拒绝并返回 HRESULT）。

| 对象 | 拥有者 | 生命周期 |
|------|--------|----------|
| 辅助窗口 / HDC / HGLRC（`CtGlContext`） | `CtRenderDeviceGl` | 与设备同生共死，顺序见 §3.5 |
| VAO / VBO / FBO / 两个 program | `CtRenderDeviceGl` | 同上（步 9 建于设备，删于设备析构） |
| `CtGlTexture` / `CtGlBuffer` / `CtGlPipeline` | **调用方**（`unique_ptr`） | 必须短于设备，且**在设备 context current 时**释放（§7.3） |
| 读回暂存 `m_readback` | 设备（`unique_ptr<uint8_t[]>`，容量记在 `m_readbackCapacity`） | 首次 `readRenderTarget` 或尺寸**变大**时重建；`resizeTarget` **保留容量**（§5.2） |
| `lastTarget`（`CtGlTexture*`） | **不拥有**（借用上一帧目标） | 有效至下一次 `beginFrame` / `resizeTarget`。`detachSurface` 是 no-op，不影响它 |
| 设备本身 | 调用方（`createRenderDevice` 返回 `unique_ptr`） | — |

---

## 8. 零分配与容量

### 8.1 逐路径分配点（精确，不留"大致"）

| 路径 | 堆分配 | 手段 |
|------|--------|------|
| `beginFrame` / `draw` / `endFrame` | **0** | 只用已建对象；无临时容器 |
| `uploadVertices` | **0** | 预分配 VBO + orphaning（驱动侧内存，不是 `operator new`） |
| `uploadTexture` | **0** | `GL_UNPACK_ROW_LENGTH` 直接声明行距（D3D11 在此会重排 → 一次分配，E10） |
| `readRenderTarget`（暂存已存在且容量够） | **0** | `glReadPixels` 直接写设备持有的缓冲（§8.3） |
| `readRenderTarget`（首次 / 尺寸变大） | **1** | `new (std::nothrow)` 申请 `w*h*4`；失败 → `kOutOfDeviceMemory`，**不终止**（§8.3） |
| `createTexture` / `createBuffer` / `createPipeline` | 每资源 1 次 | `new (std::nothrow)`；非逐帧 |
| **`create()`（每设备 1 次）** | **3 次** | ① `make_shared<bool>`（存活令牌，**唯一允许 catch 的点**，§3.6b）；② `new (std::nothrow) CtRenderDeviceGl`（空壳）；③ `new (std::nothrow) Impl`（持有 `CtGlApi api`）。任一失败 → `kOutOfDeviceMemory` |
| 着色器编译 / program 链接 | 引导期 1 次 | 内嵌字符串常量，无 `std::string` 拼接 |
| 资源析构 / 设备析构 | 0 | 只调 GL 删除接口 |

> R4-G6 的准确表述：**每帧热路径（`beginFrame`→`endFrame`）零分配**；`readRenderTarget` 在暂存已存在时零分配，首次调用允许 1 次（与 D3D11 的 staging 懒创建一致）。**用例 18** 按此断言（先预热一次再计数）。

### 8.2 分段上传的 GL 等价物（orphaning）

```cpp
// One segment, GL's analogue of D3D11's Map(WRITE_DISCARD) (11 section 5.2).
// Step 1 orphans the storage so the driver hands back fresh memory instead of
// waiting for the previous draw to finish reading the old one.
api.glBindBuffer(GL_ARRAY_BUFFER, m_streamVbo);
api.glBufferData(GL_ARRAY_BUFFER, kMaxVertexBufferBytes, nullptr, GL_STREAM_DRAW);
api.glBufferSubData(GL_ARRAY_BUFFER, 0, count * sizeof(CtRhiVertex), verts);
```

- **硬前提（11 §4.6 的调用顺序，必须写进实现）**：orphaning（`glBufferData(..., nullptr, ...)`）会**丢弃该缓冲中已上传但尚未 draw 的数据**。因此每个段必须 **`uploadVertices` → `draw` 立即成对**，下一次 `uploadVertices`（会再次 orphan）之前不得有待绘制的段。`CtRhiPaintBackend::flushBatch()` 正是"上传后立即 draw"（11 §5.2），本后端**依赖**这一点；若将来有人在两段之间攒数据，会静默丢几何；
- **上传不需要绑 VAO**：`glBufferData` / `glBufferSubData` 只作用于 `GL_ARRAY_BUFFER` 绑定点；
- **`draw` 必须绑 VAO**：3.3 **core** 没有可用的默认 VAO（对象 0 不可绘制），属性指针记在 VAO 里；
- **VAO 在创建期配置一次**：绑 VBO → `glVertexAttribPointer` ×3 → `glEnableVertexAttribArray` ×3（录制进 VAO），之后每帧只 `glBindVertexArray`；
- `beginFrame` **不**重建 VBO（11 §4.6 的所有权契约：流式缓冲归设备、创建期建一次）；
- `firstVertex` 段相对恒 0（11 §5.2）；`draw` 仍透传该字段以保持接口语义；
- 只有 `glBufferSubData`（不 orphan）会在 GPU 仍读旧区时触发隐式同步——这正是 E8 要封堵的写法。

### 8.3 读回：单缓冲 + nothrow 分配

```
readRenderTarget(out):
  1. 校验 lastTarget != nullptr、尺寸 > 0                    -> kReadbackUnsupported
  2. need = w*h*4; 若 need > m_readbackCapacity:
       p = new (std::nothrow) std::uint8_t[need]
       if (!p) return kOutOfDeviceMemory      // 可达：nothrow 返回 nullptr
       m_readback.reset(p); m_readbackCapacity = need
  3. glBindFramebuffer(GL_FRAMEBUFFER, m_fbo) + glFramebufferTexture2D(lastTarget)
  4. glPixelStorei(GL_PACK_ALIGNMENT, 1)
  5. glReadPixels(0,0,w,h,GL_RGBA,GL_UNSIGNED_BYTE, m_readback.get())
  6. out = {m_readback.get(), w, h, kRgba8Unorm, w*4}
```

**为什么必须 nothrow、不能用 `std::vector::resize`**（rev.2 的缺陷）：`readRenderTarget` 是 `noexcept`，`resize` 抛 `bad_alloc` 会直接 `std::terminate`，于是 §5.2 承诺的 `kOutOfDeviceMemory` **永远不可达**，也违背"异常不跨边界"。改用 `unique_ptr<std::uint8_t[]>` + `new (std::nothrow)`（与 `ct_glyph_atlas.cpp` 的 `initPages` 同一手法），失败即可上报。

**为什么单缓冲就够**（推翻 rev.1 的 staging 方案）：`glReadPixels` 的指针只需在**调用期**有效，而设备持有的读回缓冲正是"跨调用有效"——两者需求完全重合。rev.1 的"先读进 staging 再拷一份"是多余的：多 **8.29 MB** 常驻内存 + 每次读回一次 8 MB `memcpy`。

**`out.pixels` 的有效期**：到下一次 `readRenderTarget`（可能重分配）/ `resizeTarget`（**只丢弃 `lastTarget`，容量保留**，§5.2）/ 设备析构为止。注意 `resizeTarget` **不使** `pixels` 悬垂——缓冲本身不释放，只是内容失效。（rev.3 曾在两处写"释放"，与 §5.2 的"保留容量"矛盾。）

### 8.4 内存预算（单窗口 1920×1080）

| 项 | 大小 |
|----|------|
| 流式 VBO（65536 × 20 B） | 1.25 MB |
| 持久颜色目标（RGBA8） | 8.29 MB |
| 读回暂存（RGBA8，**单份**） | 8.29 MB |
| atlas 两页（512² × 2，R8） | 0.5 MB |
| **合计** | **≈ 18.3 MB** |

与 D3D11 同量级（它的 staging 也是同尺寸，只是按需创建）。

---

## 9. 可观测性

### 9.1 `glGetError` 检查策略（已定案）

| 模式 | 检查点 | 对返回值的影响 |
|------|--------|----------------|
| **默认**（`enableDebugLayer == false`） | ① `endFrame` 末尾一次；② 资源创建（`createTexture` / `createBuffer` / `createPipeline`）尾部各一次；③ 引导期每步 | ②③ **影响返回值**（映射见下）；① **只记录**，不影响返回值 |
| **`enableDebugLayer == true`** | 上述 + **每个公开入口之后**各一次 | 任何入口检测到错误 → 该入口**按下面的映射表**取值（不是 blanket `kResourceLimit`）；`void` 入口只记录；`endFrame` 同样按表取值 |

**为什么默认不在每个入口查**：`glGetError` 是同步点（会等待管线），逐调用检查会让每帧多出十几次 stalls，直接违背"热路径零分配 + 低开销"的目标。

**为什么资源创建必须查**：否则 `kOutOfDeviceMemory` 在 `createTexture` / `createBuffer` 上是**不可达的错误码**（GL 只在 `glGetError` 里报 OOM），文档就会宣称覆盖了实际测不到的分支。

映射表（用于返回值与诊断断言）：

| GL | `CtRhiError` |
|----|--------------|
| `GL_NO_ERROR` | `kOk` |
| `GL_OUT_OF_MEMORY` | `kOutOfDeviceMemory` |
| `GL_INVALID_OPERATION` | `kNotInitialized`（帧/状态机违约） |
| `GL_INVALID_VALUE` / `GL_INVALID_ENUM` | `kResourceLimit`（参数越界，与入口校验一致） |
| `GL_INVALID_FRAMEBUFFER_OPERATION` | `kResourceLimit` |

### 9.2 诊断通道

| 通道 | 内容 | 位置 |
|------|------|------|
| 模块级 | `bootDiagMissingEntry()` / `bootDiagShaderLog()` / `bootDiagClear()` | `gl/ct_gl_loader.cpp`（§4.5） |
| 设备级 | `valid()` / `lastGlErrorForTest()` / `versionStringForTest()` | `CtRenderDeviceGl`（§5.4） |
| trace | **不新增相位**：`CtRhiPhase` 是后端无关的闭合枚举，位于 `CtRhiPaintBackend`；GL 只提供错误码这一层诊断，相位记录仍由既有 trace 承担（11 §7B 不变） | — |

> **rev.1 的错误**：曾承诺"违约时由 trace 记 `kDegraded`"——设备与资源都不持有 `CtRhiTrace`（它在 `CtRhiPaintBackend` 里），这个承诺不可实现，已删除。违约可通过 `lastGlErrorForTest()` / Debug `assert` 观测。

---

## 10. 测试计划

### 10.1 目标与注册

| 目标 | 内容 | 注册条件 |
|------|------|----------|
| `rhi_tests`（既有，**GPU 无关**） | 工厂用例增加 `kOpenGL` 分支：**要么**返回设备，**要么**返回已定义的 `CtRhiError`（两种结果都通过） | 永远注册 |
| `rhi_gl_tests`（新增） | GL 设备全部用例；无 `>= 3.3 core` 时打印 `SKIP:` 并 `return 77` | `WIN32 AND CRISP_RHI_OPENGL` |

```cmake
# NOTE: the option itself is declared ONCE in src/rhi/CMakeLists.txt (section 11).
# tests/ must only READ it - re-declaring `option()` here would silently
# override the cache value and diverge from the help string used upstream.
if(WIN32 AND CRISP_RHI_OPENGL)
    add_executable(rhi_gl_tests
        main.cpp
        test_rhi_gl.cpp
        rhi_alloc_tracking.cpp   # operator new/delete anchor (zero-alloc cases)
    )
    # Same hand-written harness include path as the sibling targets.
    target_include_directories(rhi_gl_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/../event)
    target_link_libraries(rhi_gl_tests PRIVATE crisp::rhi)
    target_compile_definitions(rhi_gl_tests PRIVATE CRISP_RHI_OPENGL)
    target_compile_features(rhi_gl_tests PRIVATE cxx_std_17)
    if(MINGW)
        target_link_options(rhi_gl_tests PRIVATE -mconsole)
    endif()
    add_test(NAME rhi_gl_tests COMMAND rhi_gl_tests)
    set_tests_properties(rhi_gl_tests PROPERTIES SKIP_RETURN_CODE 77)
endif()
```

`tests/rhi/main.cpp` 需要新增一段与既有 `#ifdef CRISP_RHI_D3D11` 探针**同构**的守卫（**包括文件顶部的条件 include**，与 `main.cpp:9-11` 对 D3D11 的写法一致）：

```cpp
// near the top of main.cpp, next to the D3D11 one:
#ifdef CRISP_RHI_OPENGL
#include "rhi/gl/ct_render_device_gl.h"
#endif
```

```cpp
#ifdef CRISP_RHI_OPENGL
    // Same discipline as the D3D11 probe above: no >= 3.3 core context means
    // ctest must report SKIPPED, never FAILED.
    {
        crisp::rhi::CtRhiError probeErr = crisp::rhi::CtRhiError::kOk;        crisp::rhi::CtRhiDeviceDesc probeDesc;
        probeDesc.api = crisp::rhi::CtRhiApi::kOpenGL;
        probeDesc.surfaceSize = crisp::rhi::CtRhiSize{8, 8};
        if (!crisp::rhi::CtRenderDeviceGl::create(probeDesc, probeErr)) {
            std::printf("SKIP: no OpenGL >= 3.3 core context (%s, missing=%s)\n",
                        crisp::rhi::toString(probeErr),
                        crisp::rhi::gl::bootDiagMissingEntry()
                            ? crisp::rhi::gl::bootDiagMissingEntry() : "-");
            return 77;
        }
    }
#endif
```

### 10.2 用例表（24 项）

| # | 用例 | 判据 |
|---|------|------|
| 1 | 设备探测 + 版本解析 | `create()` 成功 → `api() == kOpenGL`、`valid()`、`supports(kTextureReadback) == true`、`supports(kMsaa) == false`；**解析 `versionStringForTest()` 的 major/minor 并断言 `>= 3.3`**（不能用前缀比较——`"4.6.0"` 不以 `"3.3"` 开头） |
| 2 | 工厂转发 | `createRenderDevice({kOpenGL})` → 设备 **或** 已定义错误（不得静默 nullptr） |
| 3 | **GL vs Ref 实心树（R4-G1 头条）** | 与 `rhi_d3d11_matches_the_reference_for_a_solid_tree` **同一份** 6 条命令流 → 逐像素 0 mismatch |
| 4 | **GL vs PixelBuffer（端到端）** | 经 `CtRhiPaintBackend` + GL 的实心树 vs `CtPaintBackendPixelBuffer` 逐像素相同（复用 `test_rhi_pixel_compare` 的树） |
| 5 | **上下方向** | 画"顶部 1 行红、底部 1 行蓝"→ 读回第 0 行红、最后一行蓝（专测 §6.1 的投影选择；照抄 D3D 写法会立即红） |
| 6 | 纹理路径 / UV / 属性位置 | 建 4×4 RGBA8 四色 quadrant → 贴满整屏 → 四象限位置正确；再与 Ref 的 textured quad 逐像素比对。**这一条同时验证 `layout(location=0/1/2)` 真的生效**（位置错配会立刻画出错图） |
| 7 | **R8 行距上传（E10 专测）** | 建 64×64 `kR8Unorm` 纹理；**先用已知图案铺满整张纹理**（`glTexImage2D(nullptr)` 的内容未定义，"未覆盖列保持原值"否则无从判定）；再上传 `width = 8`、`height = 64`、**`bytesPerRow = 64`** 的 patch（形态对齐 `ct_glyph_atlas.cpp` 的 `kMaxGlyphExtent`）→ 列 0..7 为新内容、**列 8..63 仍等于预铺图案**；断言该调用 `rhiAllocCount()` 增量为 0 |
| 8 | 持久目标 / damage | 画满帧 → 只 `beginFrame+draw` 一个小 damage 矩形 → damage 外像素与上一帧相同（同 RHI2 用例） |
| 9 | scissor 生效 | 用小于目标的 scissor 画覆盖全屏的 quad → 只有 scissor 内像素变化（验证 §6.1 的 y 不换算正确） |
| 10 | 读回契约 | `out.bytesPerRow == w*4`、`out.format == kRgba8Unorm`；两次调用的 `pixels` 指向同一缓冲；内容在下一次 `beginFrame` 后仍有效（到下次读回为止） |
| 11 | 帧严格性 | 未 `beginFrame` 就 `draw` / `uploadVertices` → `kNotInitialized`；重入 `beginFrame` → `kResourceLimit`；未在帧内 `endFrame` → `kNotInitialized` |
| 12 | 线程守门 | 异线程 `beginFrame` → `kNotInitialized`；异线程 `draw` 不崩。**注意：该断言依赖 `assertSameThread()` 在 `NDEBUG` 下返回 false（而非 `assert` abort）——与既有 `rhi_null_rejects_a_foreign_thread` 同前提，因此本用例只在 Release 构建有效** |
| 13 | `attachSurface` 语义 | `{nullptr}` → `kSurfaceNotAttached`（同 D3D11）；`{有效 HWND}` → **`kUnsupportedOperation`**；之后 `present()` 仍 `kOk` |
| 14 | 资源校验 | `createTexture` 尺寸 0 → `kTargetSizeInvalid`；`kR8Unorm + renderTarget` → `kUnsupportedFormat`；`createPipeline` 用非 RGBA 格式且 `sampleTexture == false` → `kUnsupportedFormat`（**与 D3D11 同规则**）；`sampleTexture == true` + 非 RGBA 格式 → **成功**（同 D3D11）；外来 `CtRhiTexture`（Null 设备的纹理）→ `kUnsupportedFormat` |
| 15 | `uploadTexture` 行距校验（E14） | `bpr % bpp != 0` → `kUnsupportedFormat`；`bpr/bpp < region.width` → `kResourceLimit`；区域越界 → `kResourceLimit` |
| 16 | **跨设备归属**（第二设备须在**独立线程**创建，§3.4b I1/I4） | A 设备创建的纹理交给 B 设备 → **`kResourceLimit`**（不是 UB）：`beginFrame(A 的纹理)` 在 **B 自己的线程**上调用 → `kResourceLimit`；`draw` 同线程 → 该 cmd 被**跳过**、不崩、其余 cmd 正常。**必须先满足线程亲和**（B 的入口在 B 的线程调），否则先撞 `assertSameThread()` 得到 `kNotInitialized`，测不到归属分支 |
| 17 | `resizeTarget` | 48×48 → 64×64 后 `readRenderTarget` 尺寸跟随；resize 后首次读回前 `lastTarget` 为空 → `kReadbackUnsupported` |
| 18 | **零分配（R4-G6）** | 先 `readRenderTarget` 一次预热暂存 → 之后一帧（含 2 段上传 + 多次 draw + 一次读回）`rhiAllocCount()` 增量 == 0 |
| 19 | GL 状态洁净 | 一整帧结束后 `lastGlErrorForTest() == 0`；另一个 `enableDebugLayer = true` 的设备跑同一帧也返回 `kOk`（**须先销毁上一个设备**，否则违反 I1；或改在独立线程建） |
| 20 | 资源比设备活得久 | 设备先析构、纹理后析构 → **不崩溃**、不调 GL（覆盖 §7.2 分支） |
| 21 | 资源在错误 context 下析构 | 设备存活时在另一线程析构纹理 → **不崩溃**、不调 GL（覆盖 §7.3 分支） |
| 22 | 跨后端（可选，双方可用时） | GL vs D3D11 同命令流逐像素相同；任一不可用则跳过该断言 |
| 23 | **引导失败零残留（R4-G4 判据）** | **注入方式：用超大 `surfaceSize`（如 `{1 << 20, 1 << 20}`）让步 9 的 `GL_MAX_TEXTURE_SIZE` 自检确定性失败**（§3.2 步 9）。连续 N（≥3）次 → 每次 `nullptr` + 已定义错误、`liveDeviceCountForTest() == 0`；随后用正常 `surfaceSize` 调 `create()` **成功**（证明没有残留 HWND/HGLRC 阻塞后续引导）。**已知覆盖缺口（登记）**：该注入点在 GL 名字创建**之前**失败，因此"空壳析构删 GL 对象"这一分支不被本用例覆盖；该分支由用例 20（设备先析构、资源后析构）间接验证其安全性，若要直接覆盖需额外注入"GLSL 链接失败"（RHI4a 可选） |
| 24 | **I1 同线程第二设备被拒** | 同一线程第二次 `create()` → `nullptr` + **`kResourceLimit`**；第一个设备仍可正常绘制（§3.4b I1） |

用例 3/4/5/6/7/8/9 是 G1 的直接证据；10–17 是契约证据；18 是 R4-G6；19–21 是可观测性与生命周期；22 是"同 RHI2（跨后端一致）"的字面证据；**23/24 是 R4-G4 与不变量 I1 的可证伪判据**（rev.2 缺这两条，回滚表与不变量只有文字）。

> 用例 4 之前必须先确认用例 3 通过：G1 头条不过，后续像素断言全无意义。

### 10.3 CI 预期（必须写清，避免"红了算 bug"）

`windows-latest` 上**通常没有**可用的 GL 3.3：加速桌面会话里往往只有 **GDI Generic（OpenGL 1.1.0）**，headless 会话里可能连 GL 都没有。两条路径都在引导步 5/6 失败 → `kDeviceCreationFailed` → `rhi_gl_tests` 打印 `SKIP` 返回 77 → ctest 显示 **Skipped**（不计失败）。因此：

- RHI4 的像素验收**必须在有真实 GL 3.3 的机器上本地执行**并留下日志（`build/rhi_gl_tests.log`）；
- CI 保持绿的判据是：编译通过 + `rhi_tests` 全绿 + `rhi_gl_tests` 为 Skipped。

---

## 11. 模块结构与构建

```
src/rhi/gl/
├── ct_gl_api.h                  49 个公共 GL PFN/常量（无 <GL/*>、无平台头）
├── ct_gl_platform.h             CtGlPlatform：bootstrap/resolve/surface 抽象（§18）
├── ct_gl_loader.h/.cpp          CtGlApi + 模块级诊断（§4.4/§4.5，可单测）
├── ct_gl_context.h/.cpp         平台上下文 RAII 的公共转发层
├── ct_gl_shaders.h              两条内嵌 GLSL 源（constexpr char[]）
├── ct_render_device_gl.h/.cpp   CtRenderDeviceGl（§5 逐方法 + §7 wrapper）
├── win32/ct_gl_platform_win32.h/.cpp   WGL/HWND/HDC/PFN/模块/surface
├── win32/ct_gl_context_win32.cpp       WGL bootstrap 与 context RAII
└── egl/ct_gl_platform_egl.cpp          Linux EGL surfaceless 单 TU（§18）
tests/rhi/test_rhi_gl.cpp        §10.2 的 24 项用例（Linux 同样注册）
tests/rhi/test_rhi_gl_present.cpp Win32-only present 用例
```

```cmake
option(CRISP_RHI_OPENGL "Build the OpenGL backend" ON)
set(GL_COMMON_SOURCES
    gl/ct_gl_loader.cpp gl/ct_gl_context.cpp gl/ct_gl_resources.cpp
    gl/ct_render_device_gl.cpp gl/ct_gl_shaders.h)
if(CRISP_RHI_OPENGL)
    if(WIN32)
        set(GL_PLATFORM_SOURCES
            gl/win32/ct_gl_platform_win32.cpp gl/win32/ct_gl_context_win32.cpp)
        target_link_libraries(crisp_rhi PRIVATE opengl32 gdi32 user32)
    elseif(UNIX AND NOT APPLE)
        set(GL_PLATFORM_SOURCES gl/egl/ct_gl_platform_egl.cpp)
        target_link_libraries(crisp_rhi PRIVATE EGL ${CMAKE_DL_LIBS})
        # --no-as-needed keeps libGL visible to dlsym(RTLD_DEFAULT).
    endif()
    target_sources(crisp_rhi PRIVATE ${GL_COMMON_SOURCES} ${GL_PLATFORM_SOURCES})
    set_source_files_properties(${GL_COMMON_SOURCES} ${GL_PLATFORM_SOURCES}
        PROPERTIES COMPILE_DEFINITIONS CRISP_RHI_OPENGL)
endif()

# Factory definitions are assembled EXACTLY ONCE, after both option blocks.
set(CRISP_FACTORY_DEFS CRISP_RHI_NO_PLATFORM)
if(WIN32 AND CRISP_RHI_D3D11)
    list(APPEND CRISP_FACTORY_DEFS CRISP_RHI_D3D11)
endif()
if(CRISP_RHI_OPENGL)
    list(APPEND CRISP_FACTORY_DEFS CRISP_RHI_OPENGL)
endif()
set_source_files_properties(ct_render_device_factory.cpp
    PROPERTIES COMPILE_DEFINITIONS "${CRISP_FACTORY_DEFS}")
```

**分层纪律（可机械检查）**：

| 检查 | 方式 |
|------|------|
| 公共 `gl/` 不得出现 `<GL/` 或平台头 | `grep -rn "include <GL/\|include <windows.h\|include <EGL/" src/rhi/gl --include='*.h' --include='*.cpp' --exclude-dir=win32 --exclude-dir=egl` 必须为空 |
| `gl/` 源**不**加 `CRISP_RHI_NO_PLATFORM` | 与 `d3d11/` 同：它合法 include 平台头，加了该宏就自相矛盾 |
| `gl/` 不得 include `ui/*` | `grep -rn "ui/" src/rhi/gl` 必须为空（11 §3.2） |
| 平台头只出现在平台目录 | `windows.h` 只命中 `gl/win32/` / `d3d11/`；`EGL/egl.h` / `EGL/eglext.h` / `dlfcn.h` 只命中 `gl/egl/` |

**其它文件改动（最小集）**：

| 文件 | 改动 |
|------|------|
| `src/rhi/ct_rhi_types.h` | 追加 `kUnsupportedOperation = 10`（E3） |
| `src/rhi/ct_rhi_types.cpp` | `toString` 增加该 case（`-Wswitch` 会强制） |
| `src/rhi/CMakeLists.txt` | 新增 `CRISP_RHI_OPENGL` 选项 + `gl/` 三个 TU + 链 `opengl32 gdi32 user32`；**工厂的宏列表改为合并**（见上方注释） |
| `src/rhi/ct_render_device_factory.cpp` | `#ifdef CRISP_RHI_OPENGL` 分支转发 `CtRenderDeviceGl::create` |
| `docs/style-guide.md` | 登记 `CtGlApi` 成员不用 `m_` 前缀的**唯一豁免**（ABI 镜像结构体，§4.4） |
| `tests/rhi/test_rhi_device_null.cpp` | 工厂用例增加 `kOpenGL` 分支（§10.1） |
| `tests/rhi/main.cpp` | 增加 `#ifdef CRISP_RHI_OPENGL` 探针（返回 77，§10.1） |
| `tests/rhi/CMakeLists.txt` | 新增 `rhi_gl_tests` 目标（§10.1） |
| `docs/status.md` / `docs/ui/README.md` | 已随 rev.1 更新（文档系列 + 里程碑表） |

---

## 12. 决策日志（RHI4-D1–D25）

| 编号 | 裁决 | 结论 | 依据 |
|------|------|------|------|
| RHI4-D1 | GL 版本 | **只做 `>= 3.3 core`**，无 2.1/兼容 profile 回退；4.x 设备走 3.3 路径 | §3.3 |
| RHI4-D2 | 里程碑范围 | **离屏 only**；窗口 present 留 RHI5 | §1.2；与 RHI2→RHI3 拆分同构 |
| RHI4-D3 | 上下文载体 | 设备自建**隐藏辅助窗口**（16×16 `WS_POPUP`，不显示） | §3.1；Windows 无表面无法建 context |
| RHI4-D4 | GL 头文件 | **一个都不 include**；类型/常量/PFN 本地最小声明 | §4.1；MSVC SDK 缺 `glcorearb.h` |
| RHI4-D5 | 函数表 | 自研 loader，**49 GL + 2 WGL 扩展**入口全部在引导期解析；`wglGetProcAddress` → `GetProcAddress(opengl32)` 回退 | §4.2/§4.3 |
| RHI4-D6 | 构造时序 | **单阶段构造**：`create()` 内一次完成引导，失败 → `nullptr` + `CtRhiError` + **零残留**（§3.6） | GL 没有"半初始化仍可用"的状态 |
| RHI4-D7 | 引导失败 | **RAII 全覆盖**：句柄归 `CtGlContext`、GL 名字归空壳设备析构；`create()` 只 `return`，不写回滚代码 | §3.6 / §3.6b；审查 P1-1 |
| RHI4-D8 | 销毁顺序 | **唯一权威顺序**：保持 current → 删 GL 对象 → 翻令牌 → 解绑 → 删 context → 释放 DC → 销毁窗口 | §3.5；审查 P1-2 |
| RHI4-D9 | FBO | **单实例**；`beginFrame` attach 目标纹理并校验完整性 | FBO 无尺寸状态，无需每资源一个 |
| RHI4-D10 | 流式缓冲 | 设备持有单 VBO + 每段 orphaning | §8.2；GL 的 DISCARD 等价物 |
| RHI4-D11 | 管线对象 | **值对象**（program id + 3 个标志位），不持 GL 对象 | 两条内建 program 由设备共享 |
| RHI4-D12 | 属性位置 | **GLSL `layout(location=0/1/2)`**，不用 `glBindAttribLocation` | §6.4；3.30 core 特性，少一个入口 + 少一个 link 顺序约束 |
| RHI4-D13 | 投影方向 | `ndc.y = 2y/h - 1`（**与 D3D 反号**）→ UI y ≡ 窗口 y | §6.1；读出路径零翻转。**代价已登记**：窗口坐标里整幅镜像，RHI5 present 需翻转一次 |
| RHI4-D14 | 同步 | 只靠 `glReadPixels`；无 `glFinish`/`glFlush` | §5.3 |
| RHI4-D15 | 错误通道 | 沿用 `CtRhiError`，追加 `kUnsupportedOperation = 10`；`glGetError` 检查点见 §9.1 | §9.1（E3） |
| RHI4-D16 | 资源超生 | **共享存活令牌**（`shared_ptr<bool>`）：设备析构先翻 false，资源侧检查后跳过删除而非 UB | §7.2 |
| RHI4-D17 | 资源析构前提 | 必须**设备存活 且 本设备 context current**（`CtGlContext::isCurrent()`）；否则跳过删除（Debug assert） | §7.3；审查 P1（rev.3 把 `thread::id` 判据换成 context 判据） |
| RHI4-D18 | 跨设备资源 | 资源带 `owner()` 身份；设备侧**指针比较**后拒绝（`kResourceLimit`；`draw` 内跳过该 cmd） | §7.4；GL name 跨 context 使用是 UB |
| RHI4-D19 | 读回缓冲 | **单份** `unique_ptr<uint8_t[]>` + `new (std::nothrow)`，`glReadPixels` 直接写入 | §8.3；省 8.29 MB；nothrow 让 `kOutOfDeviceMemory` 可达且不 terminate |
| RHI4-D20 | 测试注册 | `CRISP_RHI_OPENGL`（默认 ON）+ `rhi_gl_tests` + `SKIP_RETURN_CODE 77`；**该宏只能定义在 `rhi_gl_tests`** | §10.1/§10.3（E6、R4-G2） |
| RHI4-D21 | 同线程设备数 | **最多一个**（不变量 I1）：第二个 `create()` → `kResourceLimit`。需要两个设备的用例在独立线程建 | §3.4b；避免每入口 `wglMakeCurrent` 切换的代价 |
| RHI4-D22 | GL 对象删除执行者 | **唯一执行者 = `Impl::destroyGlObjects()`**（**必须幂等**），只由 `~CtRenderDeviceGl` 调用——正常析构与失败析构走同一条路；`Impl` 析构只释放内存、绝不调 GL | §3.5 / §3.6b |
| RHI4-D23 | 销毁顺序的保证方式 | **belt-and-braces**：`m_ctx` 声明在 `m_impl` **之前** → `m_ctx` 后析构。GL 删除已移入 `~CtRenderDeviceGl` 函数体（步 2）且 `Impl` 析构不碰 GL，故顺序对当前代码**不是**因果必需；保留它是为了将来若有人在 `Impl` 析构里误加 GL 调用，context 仍然存活 | §3.5 / §5.4 |
| RHI4-D24 | 设备与 `CtGlContext` 的装配 | **设备先构造（空壳），引导在其 `m_ctx` 上原地跑**；`CtGlContext` **不可复制不可移动**，不为装配而引入移动语义。`~CtRenderDeviceGl` 在空壳态（`m_impl == nullptr` / 无 context）必须全 no-op | §3.6b |
| RHI4-D25 | `CtGlApi` 表归属 | **`Impl` 的成员**（`CtGlApi api;`）；`Impl` 在 `m_ctx.create()` **之前**建好，故引导步 5/6/8 与资源共享同一张表。**绝不用 `create()` 的局部表地址**（会悬垂） | §3.6b, §7.1 |

---

## 13. 里程碑与验收

| 步骤 | 内容 | 验收（每步自证，用例号对应 §10.2） |
|------|------|--------------------------------------|
| **RHI4a** | `CtGlApi`/`loader` + `CtGlContext`（引导/回滚）+ 设备骨架 + 实心路径 | 用例 **1/2/3/5/9/11/12/13/14/16/17/18/19/20/21/23/24** 全绿；**GL vs Ref 实心树 0 mismatch**；**零分配在 1a 就成立**（用例 18 走同一帧路径） |
| **RHI4b** | 纹理路径 + 行距零拷贝 + 端到端 | 用例 **4/6/7/8/10/15/22** 全绿；`CtRhiPaintBackend` + GL 与 PixelBuffer 逐像素相同；R8 + 64 B 行距（用例 7）证明 E10 |
| 收尾 | 回写文档（若实现与本文有偏差）+ `docs/status.md` RHI 行 | `DEPLOYED_OK` |

**为什么用例 18（零分配）放在 RHI4a**：rev.1 把它排在 RHI4b，却又让 1a 声称"零分配"——1a 无法自证。分配点表（§8.1）在 1a 的路径上已经完整（`readRenderTarget` 的一次性分配也在 1a 就存在），所以 1a 就能断言。

每步流程（AGENTS.md 门禁）：**编码 → 审计子agent → 修复 → 审查子agent → 修复 → 测试部署 → `DEPLOYED_OK`**。

---

## 14. 风险与缓解

| 风险 | 影响 | 缓解 |
|------|------|------|
| CI 只有 GL 1.1 / 无 GL | `rhi_gl_tests` 全 skip，回归无覆盖 | §10.3 明确"Skipped 即合规"；RHI4 验收以本地真实 GPU 日志为准；Null/Ref 套件在 CI 仍覆盖翻译与合批 |
| 驱动光栅化差异 | R4-G1 卡住 | 只比不透明实心 + 整数坐标 + 无 MSAA + 无抖动 + NEAREST；RHI2 已用同构用例验证可行性 |
| `SetPixelFormat` 只能设一次 | 第二个设备引导失败 | 每设备新建辅助窗口（§3.4）；不做 format 试探循环 |
| `PIXELFORMATDESCRIPTOR` 字段不全 | 部分驱动引导失败 | §3.4 陷阱 2 给出必填字段表 |
| loader 漏入口 | 运行期空指针 | 49+2 入口引导期**全量**校验，缺失名进模块级诊断（§4.5） |
| 隐藏窗口在 RDP/无交互桌面不可用 | 引导失败 | 显式失败路径（`kDeviceCreationFailed`）+ skip 用例；**不**回退到软件 GL（没有等价物） |
| 抖动/sRGB/逻辑运算等默认值差异 | 逐像素偏离 1 LSB 或整体错图 | §6.3 状态基线逐条显式设置，用例 19 断言 `GL_NO_ERROR` |
| `GL_TEXTURE_MIN_FILTER` 默认 mipmap | 单层纹理"不完整"→ 采样恒 0 → 全屏黑 | 创建纹理时显式设 `GL_NEAREST`（§6.3）；用例 6 是该 bug 的哨兵 |
| 属性 location 错配 | 静默错图/黑屏 | `layout(location)` 钉死（§6.4）；用例 6 覆盖 |
| 引导失败残留句柄 | 下一次创建设备失败 | §3.6 回滚表 + `CtGlContext` RAII + **用例 23**（连续失败后仍能成功创建） |
| 上下文丢失（驱动重置） | 全部 GL 对象失效 | 首版：帧末错误 → `lastGlErrorForTest()` 可读 + 调用方重建设备；不做自动恢复 |
| 资源比设备活得久 / context 不是 current | 崩溃或删错对象 | §7.2 令牌 + §7.3 `isCurrent()` 检查；用例 20/21 |
| 同线程建两个设备 | 前者的 GL 调用作用到后者的 context（UB） | **不变量 I1**：第二个 `create()` 拒绝（§3.4b）；用例 24 |
| `readRenderTarget` 的 OOM | `bad_alloc` 穿透 `noexcept` → terminate | §8.3 用 `new (std::nothrow)`，失败 → `kOutOfDeviceMemory` |
| 读回暂存常驻 8.29 MB（1080p） | 32 位内存压力 | 与 D3D11 staging 同量级；`resizeTarget` 保留容量但不增长；总预算见 §8.4 |

---

## 15. 开放问题

| # | 问题 | 倾向方案 | 裁决点 |
|---|------|----------|--------|
| 1 | 是否需要 `glGetString(GL_RENDERER)` 进诊断 | 只进测试钩子，不进 trace（trace 是相位环，不是日志） | RHI4a |
| 2 | 读回暂存在 `resizeTarget` 后是**释放**还是**保留容量** | **已定案：保留容量**（§5.2 / §7.4 / §8.3 已统一）。内容本就失效，下次读回覆盖；省一次 8 MB 重分配 | ✅ 已在 rev.4 定案，不再是开放问题 |
| 3 | 是否加 `CtRhiFeature::kPresentation` 之类的能力位 | 首版不加：`attachSurface` 的返回码已足够表达 | RHI5 |
| 4 | 读回是否用 PBO 异步 | 首版不用（G1 需要确定性同步点） | RHI5 |

> **已关闭**：rev.1 的"`enableDebugLayer` 语义"→ 定案（E13 / §9.1）。rev.2 的"`resizeTarget` 尺寸未变是否幂等"→ §5.2 已定"一律丢弃 `lastTarget`"。#2 也已定案（保留容量）。**本表实际仍未决的是 #1 / #3 / #4。**

---

## 16. 后续

- **RHI5（可选）**：窗口 present（`wglSwapBuffers` + 第二条 context 或共享 context 方案；**必须处理 §6.1 的整幅镜像**）／MSAA／D3D12 / Vulkan。
- `docs/status.md` 在 `DEPLOYED_OK` 后增列"OpenGL 后端"与新的 ctest 计数。
- 若实现发现本文件与代码不一致，按 11 §20/§21 的先例**回写本节**并升 rev.9（当前），而不是让文档继续充当错误来源。

---

## 17. 修订记录

| rev | 说明 |
|-----|------|
| rev.1 | 初版：范围（离屏 only）、WGL 引导、49+2 入口清单、无 `<GL/*>` 头策略、逐方法契约、坐标系推导、用例、决策日志 |
| rev.2 | 架构审查 REJECT 后修订（3 P1 + 12 P2 + 9 P3） |
| rev.3 | 第二次审查 REJECT 后修订（1 P1 + 8 P2 + 13 P3），见 §17.2 |
| rev.4 | 第三次审查 REJECT 后修订（1 P1 + 7 P2 + 18 P3），见 §17.3 |
| rev.5 | 第四次审查 REJECT 后修订（2 P1 + 3 P2 + 9 P3），见 §17.4。关键：类级注释与成员顺序对齐、`create()` 失败路径的 GL 对象删除执行者写死、`dispose()` 补删 temp context、**新增 E17（忽略 `blend`/`scissorEnabled`，与 D3D11/Ref 一致）**、E11/E16 改为事实陈述 |
| rev.6 | 第五次审查 REJECT 后修订（1 P1 + 1 P2 + 11 P3），见 §17.5。关键：**新增 §3.6b** 明确"设备先以空壳构造、引导在其 `m_ctx` 上原地跑"（`CtGlContext` 不可复制不可移动），并规定空壳态析构全 no-op；消除 §3.6 的"只 return"与"必须显式删 GL 名字"的口径冲突；P3 全清 |
| rev.7 | **第六次审查 REJECT 后修订（2 P2 + 7 P3）**，见 §17.6。关键：令牌分配改 `try/catch`（`shared_ptr` 控制块无 nothrow 形式，否则 `noexcept` 下 terminate）；**删掉步 6 的显式 `destroyGlObjects()`**（空壳析构已覆盖，原方案会重复删除）；`CtGlApi` 明确归 `Impl` 持有（新增 D25）；TLS 计数登记时机写死 |
| rev.8 | RHI4a 实现回写：审计/审查闭环后全绿。与规范的两处实现偏差登记如下 |

### 17.8 rev.7 → rev.8 实现偏差登记（RHI4a）

| # | rev.7 规范 | 实际实现 | 原因 |
|---|-----------|----------|------|
| I1 | §10.1/§11 探针写在 `tests/rhi/main.cpp`（`#ifdef CRISP_RHI_OPENGL`） | 独立 `tests/rhi/gl_main.cpp` 作为 `rhi_gl_tests` 入口；`main.cpp` 真正零修改 | 更强的 R4-G2 保证：共用 `main.cpp` 虽有 `#ifdef` 隔离，但独立入口让 59 个 GPU 无关用例的编译单元完全不接触 GL 宏。两者都满足"宏只定义在 rhi_gl_tests 目标" |
| I2 | §9.1 默认模式只在 `endFrame`/资源创建/引导查 `glGetError` | `checkEntry()` 在 `!enableDebugLayer` 时直接返回 `kOk`，不调 `glGetError`；debug 模式逐入口查 | 初版实现无条件 poll 违反本条（审查 WARN-1），已修复。保留 `endFrame` 帧末 poll 作为默认诊断通道 |
| I3 | §13 RHI4a 含用例 16（跨设备归属） | 16 个用例全实现，含用例 16（独立线程建第二设备） | 无偏差，仅登记验收完整性 |

> RHI4a 实现验收：审计 CONDITIONAL→修复全部 WARN；审查 CONDITIONAL→修复 WARN-1/WARN-2；ctest **17/17** 全绿（含 `rhi_gl_tests` 16 用例），头条 GL vs Ref 实心树 0 mismatch。
>
> RHI4b 实现验收（rev.8 补记）：新增 7 个用例（4/6/7/8/10/15/22），`rhi_gl_tests` 共 **24/24** 全绿；端到端 GL vs PixelBuffer 逐像素一致、GL vs D3D11 一致。审计 CONDITIONAL→修复 WARN（case 4 补全 6 条 solid tree、函数 ≤60 行）；修复 3 个测试 bug（case 7 staging 缓冲区按完整行距分配、case 22 先铺黑底再画 quad、case 6a 按 glyph shader 的 `.r` coverage 语义设计四象限）。全量 ctest **17/17**。RHI4 整体 `DEPLOYED_OK`。

### 17.1 rev.1 → rev.2 问题闭合表（保留，供追溯）

| 档 | 审查问题 | rev.2 修订 | 位置 |
|----|----------|-----------|------|
| P1-1 | 引导失败无回滚契约 | §3.6 回滚表 + §3.7 RAII（rev.3 继续加固，见 17.2） | §3.6, §3.7 |
| P1-2 | §3.5 与 §7.2 矛盾 | 唯一权威顺序（rev.3 继续修正，见 17.2） | §3.5 |
| P1-3 | 属性 location 未定义 | `layout(location=0/1/2)` | §6.4 |
| P2-4 | 读回双缓冲矛盾 | 改单缓冲（rev.3 补 nothrow） | §8.3 |
| P2-5 | `missingEntryForTest()` 不可达 | 模块级诊断 | §4.5 |
| P2-6 | 资源析构前提未定义 | §7.3（rev.3 改判据） | §7.3 |
| P2-7 | `kOutOfDeviceMemory` 不可达 | 资源创建尾部查错（rev.3 统一映射） | §9.1 |
| P2-8 | `createPipeline` 规则不一致 | 逐字照搬 D3D11 | §5.2 |
| P2-9 | `enableDebugLayer` 双重身份 | 定案进 §9.1 | §9.1 |
| P2-10 | E10 无用例 | 用例 7 | §10.2 |
| P2-11 | PFD 字段缺失 | §3.4 字段表（rev.3 校正事实） | §3.4 |
| P2-12 | `draw` 归属校验 | 跳过该 cmd | §5.2 |
| P3-1…P3-9 | 引用/措辞/编号/清单 | 均已改（rev.3 再修 3 处，见 17.2） | §2, §7, §10 |

### 17.2 rev.2 → rev.3 问题闭合表

| 档 | 审查问题 | rev.3 修订 | 位置 |
|----|----------|-----------|------|
| **P1** | 用例 16 要求"两个 GL 设备"，但 §5.1/§1.3 说 context 创建后永不迁移 → 同线程两设备必然跨 context 操作；§7.3 用 `thread::id` 判据无法区分"本设备"与"别的设备"（并错误宣称 `wglGetCurrentContext` 无法区分） | **新增 §3.4b 不变量 I1–I4**：同线程最多一个设备（第二个 `create()` → `kResourceLimit`，`thread_local` 计数）；**I4 规定双设备用例必须在独立线程**；**§7.3 判据改为 `CtGlContext::isCurrent()`（`wglGetCurrentContext() == m_coreCtx`）**，`wglGetCurrentContext` 列入第 5 个直接链接 `wgl*`；新增 E15 / RHI4-D21 / 用例 24 | §3.4b, §4.2, §7.3, §2, §12, §10.2 |
| P2-1 | §3.7 说"不依赖 `CtGlApi`"，但步 5/6 需要它的 WGL 指针 | `create(CtGlApi& api, ...)`；并删除"不依赖"的断言 | §3.7 |
| P2-2 | §3.5 步 1 无接口可表达（只有 const `current()`）；`~CtGlContext` 写"Steps 2–7"但 GL 对象归设备 | 补 `isCurrent()` / `ensureCurrent()`；`~CtGlContext` 改为"步 4–7"；§3.5 增加"步 1–3 归设备、4–7 归 context"的归属说明 + 成员顺序保证 | §3.5, §3.7, §5.4 |
| P2-3 | §3.4 陷阱 2 的论据是反的（`PFD_TYPE_RGBA == 0`、`PFD_TYPE_COLORINDEX == 1`） | **事实校正**：零值恰好正确；真正风险是 `nSize`/`dwFlags`/`cColorBits`/`cAlphaBits` 漏填；新增 `iLayerType` 行与"逐字段显式赋值是为了不依赖零值"的说明 | §3.4 |
| P2-4 | §8.3 步 2 的 `resize` 在 `noexcept` 下会 terminate，`kOutOfDeviceMemory` 不可达 | 改 `unique_ptr<uint8_t[]>` + `new (std::nothrow)`，失败返回 `kOutOfDeviceMemory`；§8.1/§8.3 同步 | §8.3, §8.1 |
| P2-5 | §5.2 与 §9.1 的错误映射双源（`createTexture` 的"其他 → `kDeviceCreationFailed`" vs §9.1 映射；`endFrame` 的 blanket `kResourceLimit`） | **§9.1 定为唯一来源**：§5.2 所有涉及 GL 错误的行改为"按 §9.1 映射表"；删 `endFrame` 的 blanket 值 | §5.2, §9.1 |
| P2-6 | R4-G4 的"零残留"没有用例；§14 误引用例 13 | **新增用例 23**（连续失败后 `liveDeviceCountForTest()==0` 且能成功创建）；§14 改为引用用例 23 | §10.2, §14, §1.1 |
| P2-7 | `draw` 未定义 "textured 但 `texture == nullptr`"（D3D11 会 `continue`） | §5.2 `draw` 列出**四个跳过条件**，②就是该情形（与 D3D11 同）；solid 管线不采样、不绑纹理 | §5.2 |
| P2-8 | E11"R8+RT 是两端唯一差异"不成立（`uploadTexture` 另有两条件、`createBuffer` 映射不同） | 新增 **E14**（两条额外行距校验）；E11 限定为"`createTexture`/`createPipeline` 的错误码上唯一差异"；§5.2 相关行标注 E14 | §2, §5.2 |
| P3-1 | §17.1 的 P3-8 编号写错（Release 前提在用例 12，不是 11） | rev.3 用例表把该注释放到 12，§17.1 保留历史但标注"编号见正文" | §10.2 |
| P3-2 | "类注册不注销"的理由不准确 | 改为"窗口类**进程级共享**，注销会破坏第二个存活设备" | §3.6 |
| P3-3 | R4-G2 漏了 `main.cpp` 探针属于既有文件；未说明宏只能定义在 `rhi_gl_tests` | R4-G2 补两句：该探针是**新增**；`CRISP_RHI_OPENGL` **只能**定义在 `rhi_gl_tests`（否则 59 个 GPU 无关用例会整体 skipped）；RHI4-D20 同步 | §1.1, §12 |
| P3-4 | §4.4/§4.5/§7.1 代码块缺 `#pragma once` + `#ifdef` 守卫；诊断函数归属三处不一 | 三处代码块全部加守卫；`CtGlApi` 落 `ct_gl_api.h`、`glResolve*` + `bootDiag*` 落 `ct_gl_loader.h`（§11 文件树同步） | §4.4, §4.5, §7.1, §11 |
| P3-5 | `CtGlTexture` 用 `std::thread::id` 但头文件没 `<thread>`；`CtGlBuffer` 只有 `/* ... */`；`<vector>` 未用 | 改为持 `const CtGlContext*`（消掉 `<thread>`）；`CtGlBuffer` 给完整声明；删 `<vector>` | §7.1, §5.4 |
| P3-6 | `aliveToken()` 无调用方，多余暴露；`Impl*` + `delete` 与"不用裸 new/delete"相抵 | `aliveToken()` 删除，改 `liveDeviceCountForTest()`（I1 的用例 24 需要它）；`Impl` 改 `std::unique_ptr<Impl>` | §5.4 |
| P3-7 | style-guide §7 豁免合规，但 `CtGlApi` 还带 `resolve*()` 成员，"只做函数指针表"边界模糊 | **把 `resolveWgl`/`resolve` 改成自由函数** `glResolveWgl` / `glResolve`（`ct_gl_loader.h`），`CtGlApi` 只留指针 + `complete()` | §4.4, §4.5 |
| P3-8 | §8.2 缺 orphan 的硬前提（会丢弃已上传未绘制数据） | §8.2 首条改为"**每段 upload→draw 立即成对**，下次 orphan 前不得有待绘制段" | §8.2 |
| P3-9 | §6.3 说"按 `scissorEnabled`"但未说明 `false` 要 `glDisable` | 设置时机表与逐条基线表都改为**双向 enable/disable**；`GL_BLEND` 同。**（rev.5 修正：双向设置本身是错的，见 §17.4 与 E17——改为常开、忽略管线标志）** | §6.3 |
| P3-10 | 步 9 只查 `GL_MAX_TEXTURE_SIZE >= 512`，但持久目标常是 1080p | 步 9 改为"`>= max(512, desc.surfaceSize)`"，并在 §5.2 `createTexture` 注明超限走 `kDeviceCreationFailed` | §3.2, §5.2 |
| P3-11 | 用例 7 的"列 8..63 保持原值"不可判定（`glTexImage2D(nullptr)` 内容未定义） | 用例 7 改为"**先铺已知图案**，再断言未覆盖列等于该图案" | §10.2 |
| P3-12 | §15 Q2 与 §5.2 已定案重叠 | §15 Q2 改述为"暂存容量是否复用"这一真正的未决点；并加"已关闭"注 | §15 |
| P3-13 | `m_classRegistered` 是死成员；Debug assert 位置两处不一 | 删除该成员；§7.3 写明 assert 点在**资源析构**，§9.2 只描述可观测通道 | §3.7, §7.3, §9.2 |
| P3-14 | `...ForTest` 命名与"生产日志也要读"矛盾 | 改名 `bootDiagMissingEntry()` / `bootDiagShaderLog()` / `bootDiagClear()`（去 `ForTest`） | §4.5, §9.2, §10.1 |

### 17.3 rev.3 → rev.4 问题闭合表

| 档 | 审查问题 | rev.4 修订 | 位置 |
|----|----------|-----------|------|
| **P1** | §5.4 成员声明顺序（`m_impl` 在 `m_ctx` 之前）使 `m_ctx` **先**析构 → `Impl` 里的 `glDelete*` 在已拆的 context 上执行；三处注释均把逆序析构说反；且"删 GL 对象"有两个执行者（§3.5 步 2 与 §3.6 步 9 各指一个） | ① **声明顺序改为 `m_ctx` 在前、`m_impl` 在后**（→ `m_ctx` **后**析构），两处注释改为正确表述；② **唯一执行者 = `Impl::destroyGlObjects()`，由 `~CtRenderDeviceGl` 函数体在 `ensureCurrent()` 之后调一次**，`Impl` 析构只释放内存；③ §3.5 改写为 5 步并明确"步 1–3 归设备函数体、步 4–5 归 `~CtGlContext`"；④ 新增 **§3.5b**（`resetCurrent()` / `dispose()`）与 RHI4-D22/D23 | §3.5, §3.5b, §5.4, §12 |
| P2-1 | `liveDeviceCountForTest()` 被注释吞掉且是 private，用例 23 无法实现 | 独立成行 + **移到 public**（注明用例 23/24 依赖它）；RHI4-D20 附近同步 | §5.4 |
| P2-2 | 用例 23 没有"如何制造引导失败"的机制 | **注入点 = 超大 `surfaceSize` 让步 9 的 `GL_MAX_TEXTURE_SIZE` 自检确定性失败**，并写进用例 23 判据 | §10.2, §3.2 |
| P2-3 | §5.2 `draw` 的跳过条件与 D3D11 不对称（③ 在 `dynamic_cast` 失败时也取 `owner()`；缺退化矩形分支；"四个条件"分类错） | 改为**三个跳过条件 + 一条行为说明**：③ 明确"先转型再取 owner"；**新增退化 scissor（`w<=0\|\|h<=0` → `continue`）**（否则 `glScissor` 报 `GL_INVALID_VALUE`，破坏用例 19）；solid 不绑纹理降级为行为说明 | §5.2 |
| P2-4 | `resizeTarget` 对读回缓冲"释放"（§8.3）vs"保留容量"（§5.2/§7.4）矛盾；§15 #2 同时"已定案"和"待裁决" | **统一为"保留容量"**：§5.2/§7.4/§8.3/§14 一致；§15 #2 标"✅ 已定案，不再是开放问题" | §5.2, §7.4, §8.3, §14, §15 |
| P2-5 | §7.2 仍写 `onOwnerThread`（被否定的线程判据残留） | 改为 `m_ctx->isCurrent()` | §7.2 |
| P2-6 | §2 E11 的"唯一差异"仍过宽（`createPipeline` 的失败面、`createBuffer` 的映射与 0 长度差异未登记） | E11 **收窄为"`createTexture` 的唯一错误码差异"**；**新增 E16** 登记 `createPipeline` / `createBuffer` 两条差异；§5.2 两行补"与 D3D11 的差异" | §2, §5.2 |
| P2-7 | §9.1 debug 模式行写"返回 `kResourceLimit`"，与同节映射表冲突 | 改为"**按映射表**取值（不是 blanket `kResourceLimit`）" | §9.1 |
| P3-1 | 头部版本仍写 rev.2；§16 写"升 rev.3" | 头部改 **rev.4**；§16 改"升 rev.5" | 头部, §16 |
| P3-2 | §17.2 P3-10 未落地（步 9 与 §5.2 仍是旧文本） | 步 9 改为 `max(512, surfaceSize)` 并说明它同时是用例 23 的注入点；§5.2 `createTexture` 补 `GL_MAX_TEXTURE_SIZE` 超限 → `kResourceLimit` | §3.2, §5.2 |
| P3-3 | §17.2 P3-7 只改一半（§3.1 mermaid / 步 5 / 步 8 / §4.3 仍写 `resolveWgl`/`resolve`） | 全部改为 `glResolveWgl` / `glResolve` | §3.1, §3.2, §4.3 |
| P3-4 | `wgl*` 直接链接计数：E1 写 4、§4.2 写 5 | E1 改为 **5 个**（含 `wglGetCurrentContext`） | §2 |
| P3-5 | §12 标题 D1–D20，表内到 D21（现已 D23） | 标题改 **D1–D23** | §12 |
| P3-6 | §4.1 "唯一允许的 include：`<windows.h>`"与项目/标准库 include 冲突 | 改述为"唯一允许的**平台**头"，并加一句说明项目头与标准库照常 include | §4.1 |
| P3-7 | §3.7/§4.5 代码块不自包含（`CtRhiError`、`CtGlApi` 未声明；`.cpp` 的 include 未说） | §3.7 加 `#include "ct_rhi_types.h"` + 说明 `.cpp` 需 include `ct_gl_api.h`；§4.5 的 `CtGlApi&` 由 `ct_gl_api.h` 提供（文件树已列） | §3.7, §4.5 |
| P3-8 | `valid()` 缺 `return` | 已修正为 `return m_hwnd != nullptr && m_coreCtx != nullptr;` | §3.7 |
| P3-9 | §4.4 代码块错乱（游离 `namespace`、重复注释） | 重写为单一段落：守卫 → forward decl → `struct CtGlApi` → `complete()` | §4.4 |
| P3-10 | §3.5 步 3/4 挤在同一行 | 重写为 5 行独立步骤 | §3.5 |
| P3-11 | §5.2 仍写"`nothrow` 或 `try/catch`"；`m_readbackPixels` 与 `m_readback` 命名不一 | 统一为"**只用 `new (std::nothrow)`**"、`m_readback` | §5.2, §8.3 |
| P3-12 | §5.2 `uploadTexture` 的"非本设备纹理 → `kUnsupportedFormat`"与 §5.1/§7.4 的归属规则冲突 | 拆成"`dynamic_cast` 失败 → `kUnsupportedFormat`；`owner() != this` → `kResourceLimit`" | §5.2 |
| P3-13 | §1.3 "context current 即线程归属"是被 I2/I3 取代的旧表述 | 改为"归属由线程亲和决定，current 由入口 `ensureCurrent()` 保证" | §1.3 |
| P3-14 | §5.2 "为什么 blit/present 返回 kOk"整段重复两次 | 删除重复段 | §5.2 |
| P3-15 | §8.3 伪代码未定义 `w`/`h` 来源 | 注明取自 `lastTarget->desc()`；§5.2 同步 | §8.3, §5.2 |
| P3-16 | 用例 19/16 与 I1 的交互未写清 | 用例 16 写明"须在 B 自己的线程调用，否则先撞线程亲和"；用例 19 写明"须先销毁上一个设备（或改线程）" | §10.2 |
| P3-17 | §10.1 重复 `option(CRISP_RHI_OPENGL …)`，帮助串与 §11 不同 | 改为"选项只在 `src/rhi/CMakeLists.txt` 声明一次，tests 只读" | §10.1 |
| P3-18 | §3.4 缺 `cDepthBits` / `bReserved` / `dwVisibleMask` 的意图 | 字段表补齐三个（`cDepthBits = 0`） | §3.4 |

### 17.4 rev.4 → rev.5 问题闭合表

| 档 | 审查问题 | rev.5 修订 | 位置 |
|----|----------|-----------|------|
| **P1-1** | §5.4 类级 Doxygen 仍写"declaring `m_ctx` **after** `m_impl`"，与代码块里 `m_ctx` 在前相反（§17.3 自述已改，实际只改了成员注释） | 类级注释改为"`m_ctx` **MUST be declared BEFORE** `m_impl` so that it is destroyed AFTER it"，与 §3.5 / RHI4-D23 三处同构 | §5.4 |
| **P1-2** | §3.6 仍把"步 9 建成的 GL 对象"交给"设备成员的析构"，但 `create()` 失败路径上**没有**设备对象可析构；且与 §3.5 / D22 的"`Impl` 析构不碰 GL"冲突 → 该路径无人删除 | §3.6 改为：**唯一执行者 = `Impl::destroyGlObjects()`**，两种调用情形列表——正常运行由 `~CtRenderDeviceGl`（§3.5 步 2），**`create()` 步 9 失败时由 `create()` 自己在 `return nullptr` 前显式调用**（局部 `unique_ptr<Impl>` 只释放内存）；步 9 行的"删 GL 对象"改写为该函数名 | §3.6, §3.5 |
| P2-1 | §3.5b `dispose()` 只删 core，步 4/5/6 失败时只有 temp → temp 永不删除；`releaseAll()` 声明了但全文无调用点 | `dispose()` 扩为"删 core → **删 temp** → ReleaseDC → DestroyWindow"并说明为何必须；**删除 `releaseAll()`**，回滚统一走 `~CtGlContext` = `resetCurrent(); dispose();` | §3.5b, §3.7 |
| P2-2 | §5.2/§6.3 让 GL 按管线双向设置 `blend` / `scissorEnabled`，但 D3D11（`ScissorEnable = TRUE` 恒定、`beginFrame` 一次性 `OMSetBlendState`）与 Ref 都**忽略**这两个字段 → 跨后端像素不一致；且"与 D3D11 等价"的措辞不成立 | **新增 E17**：GL **也忽略**这两个字段（混合恒开预乘、scissor 恒开按 `cmd.scissor`）；§5.2 `draw` 改为"三个跳过条件 + 两条行为说明"（忽略管线标志 / solid 不绑纹理），退化 scissor 仍跳过以对齐 D3D11；§6.3 两张表把 `GL_BLEND`/`GL_SCISSOR_TEST` 改为**常开**；`createPipeline` 行注明"只记录、不被 draw 使用" | §2, §5.2, §6.3 |
| P2-3 | E11 仍称"唯一差异"（但 §5.2 新增了 `GL_MAX_TEXTURE_SIZE` 分支、D3D11 有 SRV/RTV 失败分支）；E16 漏了 GL 的包装分配与 `createBuffer` 的**映射**差异 | E11 改为"GL **新增**的唯一拒绝条件是 R8+RT"，明确不宣称"唯一差异"；**E16 扩为四条**（管线值对象无编译分支 / 三者都有 nothrow 包装分配 / `createBuffer` 的 0 长度与映射差异 / `createTexture` 的 SRV-RTV 换 `GL_MAX_TEXTURE_SIZE`） | §2 |
| P3-1 | 行"解绑（`CtGlContext::dispose` 的第 1 步）"与 §3.5b 冲突 | 改为"`~CtGlContext` 的第 1 步"；步 5 补"删 core → 删 temp" | §3.5 |
| P3-2 | §3.7 历史注写"步 4–7"，与 5 步制不符 | 改为"步 4–5" | §3.7 |
| P3-3 | §4.4 代码块错乱（`namespace` 在 `#pragma once` 之前、Doxygen 重复） | 重写为单一段落（守卫 → 注释 → `struct CtGlApi` → `complete()`） | §4.4 |
| P3-4 | 行注释 `// resolve():` 是改名残留 | 补"implemented by glResolveWgl / glResolve in ct_gl_loader.cpp" | §4.3 |
| P3-5 | `ct_gl_resources.h` 未声明 `CtGlContext` / `CtRenderDeviceGl`；`ct_gl_loader.h` 未声明 `CtGlApi` | 两处均补前置声明（并注明"identity/liveness query only，绝不解引用"） | §7.1, §4.5 |
| P3-6 | §17.2 P3-10 的历史行与正文码值不一致 | 历史表保留原样（属历史记录），并在 §17.3 P3-2 声明正文已改对；正文 §5.2 现为 `kResourceLimit` | §5.2 |
| P3-7 | §5.2 自称"三个跳过条件"却列四条 `continue` | 重写为"三个跳过条件 + 两条行为说明"（退化 scissor 归入行为说明，因为它无条件跳过） | §5.2 |
| P3-8 | `struct Impl;` 在 public 区 | 移入 `private:` | §5.4 |
| P3-9 | `m_alive` 的赋值时机未写 | 构造函数签名改为 `CtRenderDeviceGl(std::unique_ptr<Impl>, std::shared_ptr<bool> alive)`，注释说明令牌在 `create()` 内建好后移入 | §5.4 |

### 17.5 rev.5 → rev.6 问题闭合表

| 档 | 审查问题 | rev.6 修订 | 位置 |
|----|----------|-----------|------|
| **P1** | `CtGlContext` 声明了析构 + `= delete` 拷贝 → **既不可复制也不可移动**；而它是设备的**值成员**，唯一构造函数又不接收它。§3.6 又说"步 9 失败时没有设备对象可析构"。三者同时成立时**装配无解**，编码方必须自己发明所有权转移 | **新增 §3.6b**：定案 **方案 (a)**——设备先以 `new (std::nothrow)` 建出**空壳**（`m_impl == nullptr`、`m_ctx` 未初始化），引导在 `device->m_ctx.create(...)` 上**原地**跑；步 5（即引导步 8/9）失败时 `create()` 显式调 `impl->destroyGlObjects()` 后 `return nullptr`。并列出四条**必须同时成立**的断言（空壳态 `~CtRenderDeviceGl` 步 1–3 全 no-op；`ensureCurrent()` false 时跳过删对象；步 3 失败不删；步 5 失败必须删）。新增 **RHI4-D24** | §3.6b, §5.4, §12 |
| P2 | §3.6 同一小节里"所有失败路径**只** `return nullptr`，**不得**手写回滚"（强制）与"步 9 失败由 `create()` 显式调 `destroyGlObjects()`"直接冲突 | 改写为：句柄回滚一律由 RAII 承担；**"删除 GL 名字"是唯一允许出现在 `create()` 里的显式回滚动作**（并说明原因：GL 名字不受任何 RAII 类型保护）。§3.2 开头的"纪律"同步加此例外。**（注：此"例外"已被 rev.7 取消——详见 §17.6 P2-2：空壳析构本身即 RAII，"显式调用"反成双删。此处仅存历史）** | §3.6, §3.2 |
| P3-1 | §2 E11 写"另有 E16 的三条"，E16 自述四条 | 统一为**四条** | §2 |
| P3-2 | §5.2 `draw` 称"三个跳过条件"但实际四个 `continue` | 改为**四个跳过条件**（④ 退化 scissor 明确"**必须先于 `glScissor` 判断**"）+ 两条行为说明；与 `d3d11.cpp` 的 `r<=l\|\|b<=t → continue` 对齐 | §5.2 |
| P3-3 | §6.3 两张表对 `GL_SCISSOR_TEST` 的时机不一致（"每次 draw enable"vs"创建期 enable 一次"） | 统一为**创建期一次**：设置时机表把 `glEnable(GL_SCISSOR_TEST)`/`glEnable(GL_BLEND)` 并入"设备创建（步 9）一次"行，`每次 draw` 行只剩 `glScissor` | §6.3 |
| P3-4 | §6.4 GLSL 用 `vw`/`vh` 但只声明了 `viewportSize` | 改为 `viewportSize.x` / `viewportSize.y`（不留未声明标识符） | §6.4 |
| P3-5 | §3.7 `class CtGlApi;` 与 §4.4 `struct CtGlApi` 的 class-key 不一致（MSVC C4099） | 统一为 `struct CtGlApi;` 并注明原因 | §3.7 |
| P3-6 | RHI4-D22 只写"由 `~CtRenderDeviceGl` 调用"，漏第二种情形 | 补"**或 `create()` 在步 9 失败时于 `return nullptr` 前**"，与 §3.6b 同构 | §12 |
| P3-7 | §15 结尾注写"剩下 #2"，但 #2 已标已定案 | 改为"**#1 / #3 / #4**" | §15 |
| P3-8 | `CtGlPipeline::blendEnabled()` / `scissorEnabled()` 无调用方；`ct_gl_resources.cpp` 需 include `ct_gl_context.h` 未说 | 访问器保留但**注明"仅供用例断言，draw 从不使用"**；补 `.cpp` 的 include 说明 | §7.1 |
| P3-9 | §8.1 分配点表未列 `create()` 每设备 2 次对象分配 | 新增一行：`new (std::nothrow) CtRenderDeviceGl` + `new (std::nothrow) Impl`，失败 → `kOutOfDeviceMemory` | §8.1 |
| P3-10 | §10.1 的 `main.cpp` 探针缺 `#ifdef CRISP_RHI_OPENGL` 下的 `#include` | 补条件 include 片段，与既有 D3D11 探针逐行同构 | §10.1 |
| P3-11 | §6.5 未说明 E17 是否构成差异 | 加一行"三端都忽略 `blend`/`scissorEnabled`，**不构成** GL-vs-Ref 差异" | §6.5 |

### 17.6 rev.6 → rev.7 问题闭合表

| 档 | 审查问题 | rev.7 修订 | 位置 |
|----|----------|-----------|------|
| **P2-1** | §3.6b 步 2 的 `make_shared<bool>(true)` 在实参求值时分配，失败抛 `bad_alloc`；`create()` 是 `noexcept` → **terminate**，与 §8.3 的整段立论、§5.2「异常」行、R4-G4 冲突；且 §8.1 说"2 次分配"实际 3 次且第 3 次不可映射 | ① 令牌分配**显式 `try/catch` → `kOutOfDeviceMemory`**，并说明"`shared_ptr` 控制块无 nothrow 形式，这是全文唯一允许的 `catch`"；② §5.2「异常」行登记该例外；③ §8.1 改为**3 次**并逐项列出（令牌 / 空壳 / `Impl`） | §3.6b, §5.2, §8.1 |
| **P2-2** | §3.6b 步 5 显式调 `destroyGlObjects()` 后 `return nullptr`，空壳析构又会调一次 → 同一路径删除两次；D22 与断言的"调用一次"不成立；且 `destroyGlObjects()` 幂等性未定义 | **删除步 6 的显式调用**：失败只 `return nullptr`，由空壳析构（`ensureCurrent()` → `destroyGlObjects()`）完成删除，**一次且仅一次**。同步：§3.6「实现手法」改为"全部 RAII、不写回滚代码"、§3.2 纪律段、§3.6 步 9 行、D22、D7。另补 **`destroyGlObjects()` 必须幂等** 作为防御性要求 | §3.6b, §3.6, §3.2, §12 |
| P3-1 | `CtGlApi` 表归属未写 → 若用 `create()` 局部表地址会悬垂 | **`Impl` 持有 `CtGlApi api;`**，`Impl` 在 `m_ctx.create()` **之前**建好（§3.6b 步 4），引导步 5/6/8 与资源共用同一张表；新增 **RHI4-D25** 并与 §7.1 的 `const CtGlApi*` 对齐 | §3.6b, §12 |
| P3-2 | TLS 计数何时登记/释放未写（失败路径漏释放会让线程永久拒绝设备） | §5.4 `liveDeviceCountForTest()` 注释补"**只在成功路径登记、`~CtRenderDeviceGl` 释放、作用域守卫保证任何 `return nullptr` 不登记**" | §5.4 |
| P3-3 | RHI4-D7 与修正后的 §3.6/§3.2 不同构 | D7 改为"RAII 全覆盖：句柄归 `CtGlContext`、GL 名字归空壳设备析构；`create()` 只 `return`" | §12 |
| P3-4 | §3.7 注释与 §3.6 对"步 3 失败谁回滚句柄"有两种说法 | 统一为**句柄全部留给 `~CtGlContext` / `dispose()`**（幂等），`create()` 不自行回滚 | §3.6, §3.7 |
| P3-5 | `m_ctx` 在 `m_impl` 之前"必须是"属过度声明（GL 删除已移入函数体） | D23 改为 **belt-and-braces**：顺序对当前代码不是因果必需，保留以防将来有人在 `Impl` 析构里误加 GL 调用 | §12 |
| P3-6 | §12 表行序 D22/D24/D23 乱序 | 重排为 D22 → D23 → D24 → D25；标题 `D1–D25` | §12 |
| P3-7 | §6.3「设置时机」表末行"只 `glScissor`"与 §5.2 `draw` 的字面冲突 | 改为"状态基线中每次 draw 只需 `glScissor`；**其余 per-draw 动作见 §5.2**" | §6.3 |

### 17.7 第七次审查：PASS + 8 条 P3 顺手修

第七次审查 **PASS**（`READY_FOR_IMPLEMENTATION`），附 8 条不阻断的 P3。本版（rev.7 定稿）已全部写入正文，编码方无需再猜：

| # | P3 | 修订 | 位置 |
|---|----|------|------|
| 1 | TLS 计数在空壳析构上会递减未递增的计数 | 补 `bool m_registered` 守卫：**空壳从未登记，其析构不得递减** | §5.4 |
| 2 | `Impl` 在步 4 建好、步 5 才有 context，构造期若碰 GL 会出问题 | 断言表新增"**`Impl` 构造函数只成员置 0，不调用任何 GL**" | §3.6b |
| 3 | `destroyGlObjects()` 幂等未覆盖 `id == 0` | 幂等条目补"删后置 0；对 `id == 0` **跳过**" | §3.6b |
| 4 | 设备析构必须在创建线程未写 | 新增 **不变量 I5** | §3.4b |
| 5 | 步 5/8 的 `module` 实参来源未写 | 注明 `module` = `GetModuleHandleW(L"opengl32.dll")`；B 阶段该句柄已移入 `CtGlPlatformWin32` 私有成员，公共层不再出现，见 §18 | §3.2, §18 |
| 6 | §17.4/§17.5 历史行会误导追溯 | §17.5 P2 行加注"此'例外'已被 rev.7 取消，见 §17.6 P2-2" | §17.5 |
| 7 | 用例 23 的注入点在 GL 名字创建之前，空壳删对象分支未覆盖 | 用例 23 增加"**已知覆盖缺口（登记）**"，并说明由用例 20 间接验证 + 可选额外注入 | §10.2 |
| 8 | `uploadTexture` 的"空指针"歧义（`tex` 是引用） | 拆成"`dynamic_cast` 失败 → `kUnsupportedFormat`"与"**`pixels == nullptr`** → `kUnsupportedFormat`" | §5.2 |

---

## 18. rev.10：B 阶段跨平台 GL 平台抽象回写

> 本节为 rev.10 的权威增量，**覆盖** §1.2 / §4.1 / §4.4 / §11 / §17 中
> “只交付 Win32/WGL”“公共 `gl/` 可 include `<windows.h>`”“构建条件
> `if(WIN32 AND CRISP_RHI_OPENGL)`”等历史表述；RHI4 的像素契约、49 GL 入口、
> 着色器与状态基线不变。架构依据 `docs/portability/02` rev.3。

- **槽归属**：`CtGlApi` 只保留 49 个公共 GL PFN；原 2 个 WGL bootstrap 槽
  （`wglGetExtensionsStringARB` / `wglCreateContextAttribsARB`）与 5 个直接链接的
  `wgl*` 全部留在 `gl/win32/`。公共 `ct_gl_loader.h` 删除 `glResolveWgl()`，
  改为 `glResolve(CtGlApi&, CtGlPlatform&)`。
- **平台接口**：`ct_gl_platform.h` 以 `GlNativeHandle` / `GlDrawable` / `GlContext`
  不透明句柄提供 bootstrap / resolve / bootstrap-ext / surface 四组服务；
  `CtGlContext` 只持有 `std::unique_ptr<CtGlPlatform>` 并转发 `isCurrent` /
  `ensureCurrent` / `resetCurrent` / `dispose`，`dc()` / `coreContext()` 访问器删除。
- **Win32**：`gl/win32/ct_gl_platform_win32.cpp` 持有 `opengl32` 模块、隐藏窗口 /
  HDC、临时 + core HGLRC、WGL PFN 与 surface 生命周期；
  `wglGetProcAddress + GetProcAddress` 回退和 1/2/3/-1 哨兵过滤原样保留。
  WGL 扩展必须在临时 context current 期间解析，因此 `resolveBootstrapEntries()`
  落在平台 bootstrap 内，`CtGlContext::create()` 签名不变。
- **Linux EGL**：`gl/egl/ct_gl_platform_egl.cpp` 是唯一包含 `<EGL/egl.h>` /
  `<EGL/eglext.h>` / `<dlfcn.h>` 的 TU；优先 surfaceless display（失败回退
  `EGL_DEFAULT_DISPLAY`），EGL 1.5 用核心属性名，旧版走
  `EGL_KHR_create_context`；无 surface 时用 1×1 pbuffer。不依赖 X11/GBM/Qt。
- **CMake**：公共源与平台源拆为 `GL_COMMON_SOURCES` / `GL_PLATFORM_SOURCES`；
  `CRISP_RHI_OPENGL` 为唯一开关，工厂宏在 option 块之后唯一一次组装，
  初值为 `CRISP_RHI_NO_PLATFORM`。
- **测试 / CI**：`rhi_gl_tests` 在 Win32 与 Linux 均注册并须非 skip；
  `rhi_gl_present_tests` 仍 Win32-only；`portable.yml` 的 `linux-gl` job 运行
  全量 ctest 并执行三条显式 no-skip 门禁（D6）。51 个 GL 入口仍是同一份
  49 槽 loader，不存在第二个 loader 实现。

**部署证据**：CI #28（run `47477886430`）、Portable #28（run `47477886373`，
含 `linux-gl` no-skip 门禁）、Quality #28（run `47477886325`）均 SUCCESS。
#26/#27 的 `dual_run_qt` 两次瞬时失败已在 #28 消失；CI 增加失败时 dump
`dual_qt.log` / `dual_bridge.log` 的诊断步骤便于追溯。

---

DEPLOYED_OK
