# CRISP 可移植性 P1：非 Win32 宿主架构规范

> 版本：**rev.2**（rev.1 为 P1 部署回写；rev.2 按 B 阶段跨平台 GL 交叉引用更新 §11 D7）
> 基线：`docs/status.md` 路线项「Qt 宿主模式完整双跑（非 Win32 环境验证）」。
> 目标：在 Linux / GCC headless 环境编译并运行核心测试与 Qt 侧 dual-run；
> Win32 平台层与 GPU 后端保持现有行为不变。
> 状态：架构审查 rev.1 PASS；实现/审计/代码审查闭合，**DEPLOYED_OK**。

---

## 0. 审计结论

只读审计（`code-explorer`，2026-11-22）确认：核心库（`crisp_event` / `crisp_thread` /
`crisp_ui` core / `crisp_rhi` core+Null+Ref / `ui6_builder`）在 Linux 上无编译硬阻塞。
缺口集中在：

| ID | 问题 | 影响 | 裁决 |
|----|------|------|------|
| A-1 | `tests/bridge/CMakeLists.txt` 重新 `find_package(Qt6 ... Widgets)` 后未判断 `Qt6_FOUND` | Qt 安装只含 Core/Gui 时 configure 失败 | D2 |
| B-1 | `currentThreadId()` 非 Win32 返回常量 0 | 线程归属测试语义失真（假绿/假红） | D1 |
| B-2 | `QApplication` 测试未绑定 offscreen 平台插件 | headless 运行时 abort 而非 skip | D3 |
| B-3 | 无 Qt6 时 dual-run 覆盖为 0 | 跨平台 claim 无证据 | D5 要求 CI 安装 Qt6 |
| C-6 | 文档引用 `CRISP_GPU_TESTS=OFF`，CMake 无此选项 | 构建说明漂移 | 按 `docs/ui/11` D11 / `docs/ui/12` E6 既有裁决，不复活第三命名；D5 直接用现有两个 `CRISP_RHI_*` 开关 |

MSAA/sRGB/D3D12/Vulkan 与 RHI GPU 后端不属于 P1；Win32 平台窗口、32 位 MinGW
并行度限制同样不属于 P1。

---

## 1. 原则

1. **不破坏 Win32 既有行为**：所有修改要么平台分支，要么纯新增选项。
2. **不引入新运行时依赖**：只用 C++17 标准库 + 已有 Qt6 + CMake/CTest。
3. **GPU 可选总开关**：用统一选项关闭 GPU 后端，而非依赖平台隐式行为。
4. **测试可判定**：非 Win32 上保留的测试必须真实执行线程/事件语义，不允许用 ID=0 退化换取通过。
5. **CI 可复现**：ubuntu 上一条命令配置、构建、测试，headless 不需显示服务器。

---

## 2. P1 范围矩阵

| 类别 | 目标 | Linux 行为 |
|------|------|-----------|
| 核心库 | `crisp_event` / `crisp_thread` / `crisp_ui` / `crisp_rhi`(core+Null+Ref) | 保留 |
| 核心测试 | `event_tests` / `thread_tests` / `ui_tests` / `rhi_tests` / `ui6_builder_tests` / `ui6_golden_tests` | 保留 |
| Qt 桥测试 | `qt_bridge_tests` / `ui3_qt_mapper_tests` | Qt6 可用时保留，offscreen 运行 |
| Dual-run（Qt 侧） | `dual_run_qt` / `dual_run_bridge` / `dual_compare` / `dual_run_ui_qt` | Qt6 可用时保留，offscreen 运行 |
| Win32 平台 | `ui3_platform_tests` / `dual_run_ui_win32` / `dual_ui_compare` | 不构建（CMake 已有 `if(WIN32)`） |
| GPU 后端 | D3D11 / WGL / `rhi_d3d11_tests` / `rhi_gl_tests` / `rhi_gl_present_tests` | `CRISP_RHI_D3D11=OFF` + `CRISP_RHI_OPENGL=OFF`，不构建 |

> P1 不追求「Linux 侧复制 Win32 原生窗口」；Win32 半边缺席的 dual-run 称为
> **Qt 侧 dual-run**，比较的是「纯 Qt backend」与「CRISP bridge backend」的
> 业务日志字节一致性，不比较 Win32 原生 backend。

---

## 3. 设计裁决

### D1：线程 ID 映射

`CtThreadId` 保持 `std::uint64_t`。非 Win32 实现改为：

```cpp
std::hash<std::thread::id>{}(std::this_thread::get_id())
```

- Windows 仍用 `GetCurrentThreadId()`，行为零改动。
- 0 保留为「未设置」；哈希结果为 0 时回退为 1，避免与 unset 混淆。
- 头文件仅包含 `<thread>` / `<functional>`；`windows.h` 仍在 `_WIN32` 分支内。

### D2：Qt6 探测结果必须被各自使用点判断

顶层 `CMakeLists.txt` 仍只探测 `Qt6 COMPONENTS Core Gui`（保持核心库与 Qt 解耦）；
`src/ui/CMakeLists.txt` 二次探测 Core/Gui，`tests/ui/CMakeLists.txt` 与
`tests/bridge/CMakeLists.txt` 按需二次探测 **Widgets**。本版不强行合并为单一真源；
硬性要求是：
**每个使用 `Qt6::Widgets` 的目录必须检查本目录 `find_package` 的 `Qt6_FOUND`**。
`tests/bridge` 当前二次探测后未检查，是 P1 必须修的 configure 失败点；其余目录
已有正确 guard（审计证据见 §0 A-1）。

### D3：headless Qt 环境

新增 `cmake/CTestCustom.cmake.in`，在非 Windows 配置时生成到构建根目录：

```cmake
set(ENV{QT_QPA_PLATFORM} "offscreen")
```

CTest 自动读取构建根目录的 `CTestCustom.cmake`，因此所有 `QApplication`
测试都使用 offscreen 后端。Windows 不生成该文件，现有行为零改动。

### D4：沿用现有 GPU 选项，不新增第三命名

`docs/ui/11` D11 与 `docs/ui/12` E6 已裁决只保留 `CRISP_RHI_D3D11` /
`CRISP_RHI_OPENGL` 两个开关；本版不新增 `CRISP_GPU_TESTS`。Linux CI 直接传入：

```
-DCRISP_RHI_D3D11=OFF -DCRISP_RHI_OPENGL=OFF
```

这两个选项默认 `ON`，但 GPU 目标另受 `if(WIN32)` 守卫，非 Win32 上仍不会注册；
显式传 `OFF` 只为让构建意图可判定。既有 docs 中 `CRISP_GPU_TESTS=OFF` 的历史
措辞另按文档清理项修正，不在本版复活该命名。

### D5：CI 工作流

新增 `.github/workflows/portable.yml`：

- `runs-on: ubuntu-22.04`
- 安装 `cmake` / `ninja-build` / `g++` / `qt6-base-dev`
- 配置：`cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCRISP_RHI_D3D11=OFF -DCRISP_RHI_OPENGL=OFF`
- 构建：`cmake --build build --parallel 2`
- 测试：`ctest --test-dir build --output-on-failure`

现有 `ci.yml` 的 `on.push.branches` 补 `main`，使当前默认分支也触发 windows CI。

### D6：Qt 侧时间戳基准保持不变

`qt_translator.cpp` 现有公式 `now - (bootMs - tsMs)` 要求 `bootMs` 是
**steady_clock epoch 相对时间**。Linux 的 `steady_clock` epoch 为开机时间，
当前非 Win32 分支 `now().time_since_epoch()` 已满足该前提，结果约等于
`tsMs`（Qt 事件相对进程启动时间），不会出现巨大/负值。

因此本版**不修改**该文件。若未来改为进程启动快照，必须同时把公式整体改为
`processStart + me->timestamp()`，否则会重复累加进程运行时长。Windows 分支
仍用 `GetTickCount64()`，行为零改动。

### D7：不改造项

- `src/ui/platform/` 5 个 Win32 源保持 `if(WIN32)` 不构建，不写 POSIX 替身。
- P1 范围内 `src/rhi/gl` / `src/rhi/d3d11` 保持 Win32-only，不引入 GBM/EGL/X11/Vulkan；
  后续 B 阶段（`docs/portability/02`）在独立平台实现中扩展 Linux headless GL，
  P1 范围与 `DEPLOYED_OK` 不变。
- B-UI 阶段（`docs/ui/16` rev.3）另在独立 `src/ui/platform/x11/` 落地 X11 原生平台层，
  不改写本文 P1 范围。
- `CtBackingStore`、字体、文件路径当前无硬 Win32 依赖，不做预防性重构。

---

## 4. 施工清单

| 阶段 | 文件 | 内容 |
|------|------|------|
| A1 | `src/event/ct_thread_affinity.h` | 非 Win32 `currentThreadId()` 实现 |
| A2 | `CMakeLists.txt` | 生成 CTestCustom（非 Win32）；不新增 GPU 总开关 |
| A3 | `cmake/CTestCustom.cmake.in` | 新增 offscreen 环境模板 |
| A4 | `tests/bridge/CMakeLists.txt` | 为自有 Qt6 Widgets `find_package` 增加 `Qt6_FOUND` guard |
| A5 | — | 无（D6 保持 `qt_translator.cpp` 不变） |
| A6 | `.github/workflows/portable.yml` | 新增 ubuntu job |
| A7 | `.github/workflows/ci.yml` | 补 `main` 分支触发 |
| A8 | `README.md` / `docs/status.md` | 回写 P1 状态、Linux 构建命令 |

流程：**架构审查 → 编码 → 本地 Windows 回归 → 审计 → 审查 → 文档回写**。
Linux CI 结果由 GitHub Actions 侧证据确认；本地无法运行 ubuntu job。

---

## 5. 验收判据

| ID | 判据 |
|----|------|
| V1 | Linux 使用 `-DCRISP_RHI_D3D11=OFF -DCRISP_RHI_OPENGL=OFF` configure 成功，无 GPU target 注册 |
| V2 | Linux 6 个核心测试目标 + Qt 可用时 6 个 Qt/dual 目标注册并运行 |
| V3 | `currentThreadId()` 在同一进程两个线程返回不同非零值 |
| V4 | `QApplication` 测试在 offscreen 下不 abort |
| V5 | Windows 本地全量 `ctest` 18/18 保持全绿 |
| V6 | 无新 Win32 include/链接进入非 Win32 编译路径 |

本地证据：Windows 重新 configure/build 后 `ctest` **18/18**，`thread_tests` **58**。
Linux 侧由 `.github/workflows/portable.yml` 在 GitHub Actions 验证；本环境为 Windows，
无法在本地执行 ubuntu job，CI 结果以 Actions 日志为准。

---

## 6. 风险与缓解

| 风险 | 缓解 |
|------|------|
| `CTestCustom.cmake` 未被 CTest 读取 | CI 中显式检查 `QT_QPA_PLATFORM` 生效；若失败改为逐 target `ENVIRONMENT` |
| Qt6 Widgets 在 ubuntu 包中缺失 | `qt6-base-dev` 包含 Widgets；若仍失败则该 job 视为环境问题，不降低 P1 范围 |
| 哈希 thread id 冲突 | 64-bit 哈希冲突概率极低；0 回退为 1 保持 unset 语义；V3 双线程互异用例覆盖常见退化 |
| Windows CI 未覆盖 main | D5 补 main 分支 |

---

DEPLOYED_OK
