# B：跨平台 OpenGL 后端（Linux EGL headless）

> 版本：**rev.4**（rev.0/1/2 架构审查逐轮 REJECT/CONDITIONAL；rev.3 闭合源文件边界、
> 上下文访问器、EGL core 上下文属性、工厂定义组装与文档锚点；rev.4 同步 A 阶段
> Linux X11/EGL 窗口 present，见 §8）
> 基线：`docs/portability/01-non-win32-host-architecture.md` P1 `DEPLOYED_OK`、
> `docs/ui/11-rhi-architecture.md`、`docs/ui/12-rhi4-opengl-architecture.md` rev.9、
> `docs/ui/13-rhi5-window-presentation.md` rev.4、
> `docs/ui/15-rhi7-srgb-framebuffer.md` rev.2，均 `DEPLOYED_OK`。
> 目标：不改动 Win32 行为、不引入第三个 GPU 开关，让 `CRISP_RHI_OPENGL` 在 Linux
> 上构建并跑离屏像素一致测试；X11 窗口 present 在 A 阶段由
> `docs/ui/13` rev.6 §16–§17 完成。
> 状态：架构审查 rev.3 **PASS**；B1 Win32 抽象、B2 Linux EGL headless、B3
> Linux CI no-skip 门禁与 B4 文档回写全部闭合；A 阶段 X11/EGL 窗口 present 亦已
> 全绿。远端 CI/Portable/Quality #28 与 #43 全绿，**DEPLOYED_OK**。

---

## 1. 范围与边界

### 1.1 本阶段范围（B0-B2）

1. 抽象 GL 平台层：bootstrap、入口解析、native handle 与 surface 操作。
2. Win32 实现保持 WGL/HWND/HDC 行为不变；新增 Linux EGL surfaceless 实现。
3. 在 Linux 上启用 `rhi_gl_tests`（离屏 G1 / G1-sRGB / loader / 资源契约）。
4. 新增 Linux headless CI job；CI 中不允许 77-skip 被当作全绿。
5. 同步权威文档：`docs/ui/12`、`docs/ui/13` 中 WGL 专属槽 / HWND/HDC 契约改为
   平台实现细节，公共契约使用不透明句柄。

### 1.2 非目标

- `rhi_gl_present_tests` 在 Linux 的窗口生命周期与默认帧缓冲镜像：B3。
- D3D11 跨平台、D3D12 / Vulkan、MSAA：不在 B 范围。
- 不新增第三开关；沿用 `CRISP_RHI_OPENGL`。
- 不在 P1 的 core-only 路径引入 EGL/GLX/GBM/X11 依赖。

---

## 2. 设计裁决

### D1：平台抽象与公共头硬约束

公共头（不得含平台 SDK 类型或平台调用）：

- `ct_gl_api.h`：删除 `<windows.h>`；仅保留 `<cstdint>/<cstddef>` 与 49 个 GL 槽/常量。
  `CRISP_GL_CALL` 改为 `#if defined(_WIN32) && !defined(_WIN64)` → `__stdcall`，否则为空。
- `ct_gl_context.h`：删除 `<windows.h>`；成员 `HWND/HDC/HGLRC` 改为
  `GlNativeHandle / GlDrawable / GlContext` 不透明句柄；`dc()` / `coreContext()`
  访问器改为返回 `GlDrawable` / `GlContext`（或直接删除，由平台方法持有），
  公共头不得出现 `HDC` / `HGLRC` 字样；`isCurrent/ensureCurrent/resetCurrent`
  只转发平台调用。
- `ct_render_device_gl.h`：删除 `HDC rollbackDc` 与任何 `windows.h` 传递依赖；
  `GlSurface` 变为 `{GlNativeHandle native, GlDrawable drawable}`。
- WGL 专属 PFN/常量移入 `gl/win32/ct_gl_platform_win32.h`；Win32 平台结构以**组合**
  方式持有那 2 个槽，公共 `CtGlApi` 仅保留 49 槽。

`CtGlPlatform` 接口（仅平台无关类型）：

| 组 | 方法 | 说明 |
|----|------|------|
| bootstrap | `createOffscreenContext(version)` / `makeCurrent` / `getCurrentContext` / `destroyContext` | 上下文生命周期 |
| resolve | `resolveEntry(const char*) -> void*` | 模块句柄由平台私有持有 |
| bootstrap-ext | `resolveBootstrapEntries(GlBootstrapSlots*)` | Win32 解析 2 个 WGL 槽；Linux 为 no-op |
| surface | `createSurface(native, width*, height*)` / `destroySurface` / `isValidSurface` / `swapBuffers` | `swapBuffers` 仅 Win32 使用，Linux no-op |

`glResolveWgl` 不再作为公共函数存在：Win32 平台实现 `resolveBootstrapEntries()`，
Linux 实现为空；两者均由 `CtGlContext::create()` 统一调用，故其签名与调用点不变。

### D2：EGL 引导步骤

- Win32：保留隐藏窗口 + 临时上下文 + `wglCreateContextAttribsARB` 的既有 bootstrap，
  I1（引导零残留）不变；原 `ct_gl_context.cpp` 中的 WGL 代码整体移到
  `gl/win32/ct_gl_context_win32.cpp`，公共 `ct_gl_context.cpp` 只保留转发逻辑。
- Linux：在 `gl/egl/ct_gl_platform_egl.cpp` 内按序引导（`<EGL/eglext.h>` 仅在该 TU 包含）：

| 步骤 | 动作 | 失败处理 |
|------|------|----------|
| 1 | `eglBindAPI(EGL_OPENGL_API)` | `kDeviceCreationFailed` |
| 2 | 经 `eglGetProcAddress("eglGetPlatformDisplayEXT")` 取得扩展入口；有则 `EGL_PLATFORM_SURFACELESS_MESA`，否则 `eglGetDisplay(EGL_DEFAULT_DISPLAY)` | 初始化失败则探针失败 |
| 3 | `eglInitialize()`；要求 EGL 1.5 或 `EGL_KHR_surfaceless_context` 决定能否无 surface | 不能无 surface 则回退 1x1 pbuffer |
| 4 | `eglChooseConfig()`：`EGL_RENDERABLE_TYPE ⊇ EGL_OPENGL_BIT`，RGBA8、深度 24 | 无匹配则探针失败 |
| 5 | `eglCreateContext(..., 3, 3)`；EGL 1.5 用 `EGL_CONTEXT_OPENGL_PROFILE_MASK`，旧版用 `EGL_KHR_create_context` 扩展属性请求 CORE profile | 失败则探针失败 |
| 6 | surfaceless 绑定 `EGL_NO_SURFACE`，否则绑定 `EGL_PBUFFER_BIT` drawable | 失败则探针失败 |
| 7 | `resolveEntry()` 填 49 个 GL PFN；`CtGlApi::complete()` 校验版本 | 缺项则探针失败 |

本地手动探测仍可返回 77；CI 门禁按 D6 一律要求 `Passed`。

### D3：Loader 注入

- 平台接口 `resolveEntry(const char*) -> void*`，签名不含 `HMODULE`。
- Win32：`wglGetProcAddress` + `GetProcAddress` 回退，保留原 1/2/3/-1 哨兵；
  两个 WGL 扩展由 `resolveBootstrapEntries()` 单独解析。
- Linux：`eglGetProcAddress` + `dlsym(RTLD_DEFAULT, name)` 回退；链接 `GL` 与 `EGL`
  使 libGL 符号可被 `dlsym` 找到；`dlsym` 是 `${CMAKE_DL_LIBS}` 的使用理由。
- 公共 TU `ct_gl_loader.cpp` 删除 `<windows.h>` / `wglGetProcAddress` / `GetProcAddress`
  直接使用；模块句柄与回退链全部由平台 `resolveEntry()` 承接。
- GL 命令表、`CtGlApi::complete()` 与 `bootDiag*` 保持在 `ct_gl_loader.cpp` 一份，
  平台无关；**不新增** `ct_gl_api.cpp`。
- Linux 没有 WGL 扩展解析；该步骤由 `resolveBootstrapEntries()` 的 no-op 表达，
  不产生第二个 loader 路径。

### D4：Win32 调用点到平台方法的逐项映射

公共层不得再直接出现以下调用；每项由平台方法承接：

| 原调用点 | Win32 平台方法 |
|----------|----------------|
| `registerSurface`: `static_cast<HWND>`、`GetDC`、`PIXELFORMATDESCRIPTOR`、`GetPixelFormat/DescribePixelFormat/SetPixelFormat` | `createSurface` |
| `registerSurface` 错误路径 `ReleaseDC` | `destroySurface` |
| `selectSurface` / `switchSurfaceDrawable`: `wglMakeCurrent(dc, ctx)` 与回滚 | `makeCurrent` + `getCurrentContext` |
| `releaseAllSurfaces`: `wglMakeCurrent` 回滚 | `makeCurrent` + `getCurrentContext` |
| `m_ctx.dc()` / `m_ctx.coreContext()` 访问 | 删除访问器，改由平台方法持有 |
| `unregisterSurface` / `releaseAllSurfaces`: `ReleaseDC`、`DestroyWindow` 相关 | `destroySurface` |
| `IsWindow`（`ct_render_device_gl.cpp` 多处） | `isValidSurface` |
| `resizeTarget`: `GetClientRect` | `createSurface` 输出宽高 |
| `present`: `SwapBuffers` | `swapBuffers` |
| `create`: `GetModuleHandleW("opengl32.dll")` | 平台私有模块句柄，公共层不可见 |

Linux 降级行为：

- 未启用 X11 桥接时，`CtGlPlatform::isValidSurface()` 恒为 false；
  `registerSurface()` 先做该校验并返回 `kSurfaceNotAttached`，从而兼容
  `test_rhi_gl.cpp` 的伪 handle 用例。
- 未启用 X11 桥接时，其余 RHI5 surface API 保留签名并返回
  `kUnsupportedOperation`，`readDefaultFramebufferForTest()` 返回 false。
  真实 Linux surface 由 A 阶段在 `linux-gl-present` job 中启用 `CRISP_UI_X11=ON`
  实现，不改写本 headless 降级门禁。
- 离屏 `present()` 仍为成功 no-op。

### D5：CMake 平台拆分与工厂宏合并

`src/rhi/CMakeLists.txt` 伪码：

```cmake
set(GL_COMMON_SOURCES
    gl/ct_gl_loader.cpp gl/ct_gl_resources.cpp
    gl/ct_gl_context.cpp gl/ct_render_device_gl.cpp gl/ct_gl_shaders.h)
option(CRISP_RHI_OPENGL "Build the OpenGL backend" ON)
if(CRISP_RHI_OPENGL)
    if(WIN32)
        set(GL_PLATFORM_SOURCES
            gl/win32/ct_gl_platform_win32.cpp gl/win32/ct_gl_context_win32.cpp)
        target_link_libraries(crisp_rhi PRIVATE opengl32 gdi32 user32)
    elseif(UNIX AND NOT APPLE)
        set(GL_PLATFORM_SOURCES gl/egl/ct_gl_platform_egl.cpp)
        target_link_libraries(crisp_rhi PRIVATE EGL GL ${CMAKE_DL_LIBS})
    else()
        message(FATAL_ERROR "CRISP_RHI_OPENGL has no platform backend")
    endif()
    target_sources(crisp_rhi PRIVATE ${GL_COMMON_SOURCES} ${GL_PLATFORM_SOURCES})
    # Only GL sources get this definition; the factory TU uses the single
    # assembly below and is never given a target-wide definition.
    set_source_files_properties(${GL_COMMON_SOURCES} ${GL_PLATFORM_SOURCES}
        PROPERTIES COMPILE_DEFINITIONS CRISP_RHI_OPENGL)
endif()

# 唯一一次工厂定义组装，两个 option 块之后执行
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

约束：

- `ct_gl_context.cpp` 是公共转发层；WGL bootstrap 必须位于 `gl/win32/`，不得进入公共源。
- GL 源使用一次 `set_source_files_properties(${GL_COMMON_SOURCES} ${GL_PLATFORM_SOURCES} ...)`
  设置定义；不使用 target 级定义，以免影响 core/null TU 或工厂 TU。
- 工厂 TU 的 `CRISP_RHI_NO_PLATFORM` / `CRISP_RHI_D3D11` / `CRISP_RHI_OPENGL`
  由上段唯一一次组装决定；任何平台分支禁止再次设置该 TU 的属性。
- `tests/rhi/CMakeLists.txt`：`rhi_gl_tests` 门控改为 `if(CRISP_RHI_OPENGL)`；
  `rhi_gl_present_tests` 保持 `if(WIN32 AND CRISP_RHI_OPENGL)`。
- `cmake/CTestCustom.cmake.in` 沿用 `NOT WIN32` 的 `configure_file` 守卫，
  增加 `EGL_PLATFORM=surfaceless`；`LIBGL_ALWAYS_SOFTWARE=1` 作为 GLX 兜底。

### D6：CI 策略与“禁止静默 skip”

- `portable.yml` 保留 core-only job；新增 `linux-gl` job：
  `ubuntu-22.04` + `cmake/ninja/g++` + `libegl-dev libegl-mesa0 libgl1-mesa-dev libgl1-mesa-dri`，
  配置 `CRISP_RHI_D3D11=OFF` / `CRISP_RHI_OPENGL=ON`。
- Test 步骤运行**全量** `ctest`，再执行显式门禁：

```bash
bash ci/ci_step.sh Test ctest --test-dir build --output-on-failure
grep -q 'rhi_gl_tests' Test.log
! grep -q 'rhi_gl_tests.*\*\*\*Skipped' Test.log
! grep -q 'rhi_gl_present_tests' Test.log
```

任一失败即 job 失败。本地手动探测允许 77；CI 不允许。doc 12 §10.3 的
“Skipped 即合规”只适用于 Windows CI。

### D7：文档同步

- P1 `docs/portability/01` 升 **rev.2**：修改 §0 状态行注明 B 交叉引用；D7（§11）
  从绝对陈述改为“P1 不引入 EGL/GBM/X11；后续 B 阶段（`docs/portability/02`）
  在独立平台实现中扩展 Linux headless GL，P1 范围与 `DEPLOYED_OK` 不变”。
- `docs/ui/12` 升 **rev.10**：§4.2/§4.4 的文件树补 `gl/win32` / `gl/egl`，
  `CtGlApi` 槽归属改为 49 公共 + 2 平台；§11 补工厂定义唯一组装约束；
  §17.4 的 `windows.h` grep 门禁限定公共头。
- `docs/ui/13` 升 **rev.5**：§4.1/§5 的 `HWND/HDC` 字段与方法契约改为
  `GlNativeHandle/GlDrawable`；新增 Linux B2 surface API 降级说明。

---

## 3. 验收标准

1. Win32 本地全量 `ctest` 18/18 与 `rhi_gl_tests` / `rhi_gl_present_tests` 全绿；
   Win32 平台实现是原 WGL 代码的搬迁，不改行为。
2. Linux headless（Mesa llvmpipe）配置 `CRISP_RHI_OPENGL=ON` 后，`rhi_gl_tests` 的
   G1 / G1-sRGB / loader / 资源用例全通过；无 GL 3.3 时探针失败，CI 门禁按 D6 失败。
3. 公共 GL 头与 `.cpp` 中无非 Win32 可编译路径依赖 `windows.h` / `HWND` / `HDC` /
   `HGLRC` / `__stdcall` / WGL 调用；WGL 只出现在 `gl/win32/`。
4. Linux headless 配置（`CRISP_UI_X11=OFF`）不注册 `rhi_gl_present_tests`；
   伪 handle 用例仍返回 `kSurfaceNotAttached`，其它 surface API 返回
   `kUnsupportedOperation`。X11 窗口 present 由 A 阶段的独立 job 覆盖。
5. 远端 `linux-gl` job 与既有 CI/Portable/Quality 全绿后回写 `DEPLOYED_OK`。

---

## 4. B1 实现回写（Win32 行为保持）

> 状态：`B1_LOCAL_OK_AWAITING_CI`（2026-12-05）。本节只回写 B1 的 Win32
> 平台抽象落地；B2 的 EGL headless、B3 的 Linux CI no-skip 门禁与 B4 的
> `DEPLOYED_OK` 文档回写仍待推进。

- 新增公共 `gl/ct_gl_platform.h`：`CtGlPlatform` 以
  `GlNativeHandle/GlDrawable/GlContext` 不透明句柄表达 bootstrap / resolve /
  bootstrap-ext / surface 四组服务；`glResolveWgl()` 从公共 loader 删除。
- 新增 `gl/win32/ct_gl_platform_win32.h` 与 `ct_gl_platform_win32.cpp`：
  WGL PFN/常量、模块句柄、surface 生命周期与 `SwapBuffers` 全部留在 `gl/win32/`；
  `wglGetProcAddress + GetProcAddress` 回退与 1/2/3/-1 哨兵过滤原样保留。
- 新增 `gl/win32/ct_gl_context_win32.cpp`：隐藏窗口 + 临时上下文 +
  `WGL_ARB_create_context` 引导整体搬出公共 TU。WGL 扩展必须在临时上下文
  current 期间解析，因此 `resolveBootstrapEntries()` 落在平台 bootstrap 内，
  公共 `CtGlContext::create()` 签名与调用点不变。
- `ct_gl_context.cpp` 只做平台转发；`ct_gl_loader.cpp` 的 49 槽命令表与
  `bootDiag*` 保持唯一一份，入口解析改为平台注入。
- `ct_render_device_gl.cpp` 的 surface 注册/切换/释放/resize/present/default-FB
  读取全部改走平台方法，`HDC rollbackDc` 与 `dc()/coreContext()` 访问器删除。
- CMake 拆出 `GL_COMMON_SOURCES` / `GL_PLATFORM_SOURCES`，工厂宏在 option 块之后
  唯一一次组装（`CRISP_RHI_NO_PLATFORM` + D3D11 + OpenGL）。B1 仍保留
  `if(WIN32 AND CRISP_RHI_OPENGL)` 守卫，B2 加 EGL 分支后再放宽为纯 option 门控。

验证：MinGW 8.1 全量构建通过；`ctest` 18/18；`rhi_gl_tests` 与
`rhi_gl_present_tests` 各重复 3 次无失败；代码审计 WARN 全部修复，代码审查 PASS。

---

## 5. B2 实现回写（Linux EGL headless）

> 状态：`B2_LOCAL_OK_AWAITING_LINUX_CI`（2026-12-05）。EGL TU 已完成静态审计与
> 设计审查；本机无 WSL/Linux 工具链，尚未编译运行 Linux 侧 `rhi_gl_tests`。
> B3 的 Linux CI no-skip 门禁与 B4 的 `DEPLOYED_OK` 回写仍待推进。

- 新增 `gl/egl/ct_gl_platform_egl.cpp`：唯一包含 `<EGL/egl.h>` / `<EGL/eglext.h>`
  与 `<dlfcn.h>` 的 TU。按 D2 顺序完成 `eglBindAPI` → surfaceless 平台显示
  （失败回退 `EGL_DEFAULT_DISPLAY`）→ EGL 1.5 / `EGL_KHR_surfaceless_context`
  判定 → RGBA8/depth24 config → 3.3 core context（1.5 用核心属性名，旧版用
  `EGL_KHR_create_context` 别名）→ `EGL_NO_SURFACE` / 1x1 pbuffer → 49 GL PFN。
- `resolveEntry()` 使用 `eglGetProcAddress` + `dlsym(RTLD_DEFAULT, name)`；
  CMake 用 `--no-as-needed` 包住 `GL`，确保 libGL 留在 `DT_NEEDED` 供 `dlsym` 可见。
- `resolveBootstrapEntries()` 为 no-op，不产生第二个 loader 路径。
- Linux 降级：`supportsSurfaces()` 为 false；伪 handle 仍返回
  `kSurfaceNotAttached`，`selectSurface` / `unregisterSurface` 返回
  `kUnsupportedOperation`，`readDefaultFramebufferForTest()` 为 false，
  离屏 `present()` / blit 仍为成功 no-op。共享 GL 测试用平台能力探针覆盖这些断言。
- `src/rhi/CMakeLists.txt` 改为纯 `if(CRISP_RHI_OPENGL)` 门控，Win32 走 WGL 两 TU、
  `UNIX AND NOT APPLE` 走 EGL 单 TU；工厂宏仍在两个 option 块之后唯一一次组装。
- `tests/rhi/CMakeLists.txt` 注册 Linux `rhi_gl_tests`，`rhi_gl_present_tests`
  仍限 Win32；`CTestCustom.cmake.in` 注入 `EGL_PLATFORM=surfaceless` 与
  `LIBGL_ALWAYS_SOFTWARE=1`。

验证：Win32 MinGW 8.1 全量构建与 `ctest` 18/18 在 B2 改动后仍全绿；代码审计
`CONDITIONAL` 的四条 WARN 与全部 SUGGEST 已修复；代码审查 PASS。Linux 实机
编译与非 skip 运行留待 B3 CI 门禁。

---

## 6. B3 实现回写（Linux CI no-skip 门禁）

> 状态：`B3_LOCAL_OK_AWAITING_REMOTE_CI`（2026-12-05）。CI 配置已完成静态审查；
> 本机无 Linux runner，需远端 `Portable` workflow 全绿后再进入 B4 `DEPLOYED_OK`。

- `.github/workflows/portable.yml` 保留原 `linux-headless` core-only job不变，
  新增 `linux-gl` job：`ubuntu-22.04` + `cmake/ninja/g++/qt6-base-dev` +
  `libegl-dev libegl-mesa0 libgl1-mesa-dev libgl1-mesa-dri`，配置
  `CRISP_RHI_D3D11=OFF` / `CRISP_RHI_OPENGL=ON`。
- job 级 `defaults.run.shell` 明确为 `bash -eo pipefail {0}`，使 D6 的三条
  `! grep` 门禁不依赖隐式的 Actions 默认 shell；77-skip 无法静默全绿。
- 配置后校验 `CTestCustom.cmake` 的三项环境变量，并校验
  `tests/rhi/CTestTestfile.cmake` 注册 `rhi_gl_tests`、不注册 `rhi_gl_present_tests`。
- 构建后运行**全量** `ctest`（不经 `-R` 过滤），随后按 D6 字面执行三条门禁：
  `Test.log` 中出现 `rhi_gl_tests`，且没有 `rhi_gl_tests.*\*\*\*Skipped`，
  也没有 `rhi_gl_present_tests`。
- 代码审查对 CI 配置给出 PASS；三条 P3 加固建议中“显式 shell”已采纳，另两条
  （更严格的 Test.log / CTestTestfile 正则）因 D6 字面门禁已足够且未发现实际
  旁路，暂不改动。

---

## 7. B4 部署回写（DEPLOYED_OK）

- **远端证据**：
  - CI #28，run `47477886430`，SUCCESS（core-only Windows GPU/CPU 回归）。
  - Portable #28，run `47477886373`，SUCCESS；`linux-headless` 与
    `Linux GL (EGL surfaceless, no skip)` 两 job 全绿，`rhi_gl_tests` 非 skip，
    `rhi_gl_present_tests` 未注册。
  - Quality #28，run `47477886325`，SUCCESS（分配/长稳 + clang/Debug 矩阵）。
- **瞬时抖动**：#26/#27 的 `linux-gl` job 两次在 `dual_run_qt` / `dual_compare`
  失败（与 GL 断言无关），#28 未复现；CI 追加失败时 dump
  `dual_qt.log` / `dual_bridge.log` / `Test.log` tail 的诊断步骤，便于后续追溯。
- **文档同步**：`docs/ui/12` rev.10（§18）、`docs/ui/13` rev.5（§15）、
  `docs/portability/01` rev.2（D7 交叉引用）已按 D7 回写。
- **状态**：`docs/portability/02` rev.3 架构 + B1-B4 全链闭合，**DEPLOYED_OK**。

---

## 8. A 阶段回写（Linux X11/EGL window present）

- 新增无 Xlib 依赖的 `src/platform/ct_x11_window_handle.h`，由 `CtPlatformWindowX11`
  借用给 EGL 平台；世代计数区分地址复用，生命周期归窗口对象。
- `gl/egl/ct_gl_platform_egl.cpp` 仅在 `CRISP_RHI_EGL_X11` 且 `EGL_PLATFORM=x11`
  时选择 X11 display 并请求 `EGL_WINDOW_BIT`；默认 surfaceless-first 路径不变。
- `tests/rhi/test_rhi_gl_present.cpp` 用平台适配层覆盖 HWND 与 X11 窗口，
  P1–P6 / RHI6 双窗口 / RHI7 sRGB 镜像在 xvfb 下全部通过。
- `portable.yml` 新增 `linux-gl-present` job，与 `linux-gl`、`linux-ui-native`
  并列且互不替代；两个 GL 测试目标均注册且非 skip。
- 远端证据：`6625979` 上 CI #43（`47605569722`）、Portable #43（`47605569701`）、
  Quality #43（`47605569681`）全绿；架构/代码审计/代码审查 PASS。状态
  `DEPLOYED_OK`。

---

ARCH_REVIEW_PASS_READY_FOR_IMPLEMENTATION
B1_LOCAL_OK_AWAITING_CI
B2_LOCAL_OK_AWAITING_LINUX_CI
B3_LOCAL_OK_AWAITING_REMOTE_CI
DEPLOYED_OK
A_DEPLOYED_OK
