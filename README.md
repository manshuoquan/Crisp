# CRISP

> 用现代 C++（C++17）构建的自研 GUI/应用框架；参考 Qt 的成熟设计思想，不依赖 moc/qmake。
> 当前阶段：**事件系统**（M1-M4 + E1 ✅）+ **多线程子系统**（MT1-MT4 ✅）+ **UI 控件子系统**（UI1-UI6 + O4 双跑 ✅）+ **RHI 渲染层**（RHI1a/1b/2/3/4/5/6/7 ✅）。
> 版本政策见 §7；现状总览：[docs/status.md](docs/status.md)

---

## 1. 项目简介

CRISP 用**纯标准 C++17** 实现事件、线程、UI、RHI 等子系统，参考 Qt 的成熟设计思想，不引入 moc/qmake 等构建期代码生成工具链。当前已实现四个子系统：

1. **事件系统**（`crisp::event`）——对标 `QCoreApplication` 事件分发部分（M1-M4 完成，含 Qt 桥与双跑验证）。
2. **多线程子系统**（`crisp::thread`）——对标 `QThread`/`QThreadPool`/`QFuture`/`QtConcurrent`（MT1-MT4 完成：线程生命周期、线程池、强类型任务、可取消 Future、线程→事件回传桥、并行算法、work-stealing 与 `CtPromise<T>`）。
3. **UI 控件子系统**（`crisp::ui`）——对标 `QWidget`/`QPainter`/`QStyle`/`QLayout`/QPA（UI1 对象树 + 脏区 + 轨迹 ✅、UI2 绘制基元 + PixelBuffer 后端 ✅、UI3 平台窗口双模式 + 输入全链路 + GDI 后端 ✅、UI4 基础控件集 + 布局 + 焦点链 ✅、UI5 样式系统 ✅、UI6 扩展控件 + 离线声明式 UI 工具 ✅、O4 控件树级完整双跑 Win32 vs Qt 宿主字节一致 ✅）。
4. **RHI 渲染层**（`crisp::rhi`）——GPU 后端抽象 + 实心/文本合批 + 字形 atlas + trace（RHI1a/1b 设备接口/Null 捕获/Ref 参考光栅/atlas ✅、RHI2 D3D11 离屏像素一致 ✅、RHI3 D3D11 窗口交换链 present ✅、RHI4 OpenGL 3.3 core 离屏后端含纹理路径 ✅、RHI5 GL 窗口 present ✅、RHI6 一设备多窗口 + 共享顶点缓冲 ✅、RHI7 sRGB framebuffer ✅）。

设计文档：`docs/event-system/`（01 调研 → 02 痛点 → 03 重写方案 → 04/06 重设计规范 → 08 E1 加固）、`docs/threading/`（01 架构调研 → 02 痛点 → 03 重写方案 → 04 MT4）、`docs/ui/`（01 调研 → 02 痛点 → 03 重写方案 → 04/05/06 UI1-UI3 → 07/08 UI4/UI5 → 09 O4 双跑 → 10 UI6 → 11 RHI 架构 → 12 RHI4 OpenGL → 13 RHI5 窗口 present（rev.6，含 Linux X11/EGL）→ 14 RHI6 多窗口架构 → 15 RHI7 sRGB framebuffer）、`docs/portability/`（01 非 Win32 宿主 P1 规范 → 02 Linux EGL headless GL 架构，rev.4 含 A 阶段 X11 present）、`docs/quality/`（01 P2 质量硬化规范 → 02 P3 GPU CI 实机覆盖 → 03 分配与长稳门禁 → 04 vs Qt 微基准与确定性回归门禁）。

## 2. 环境要求

| 工具 | 版本 | 说明 |
|------|------|------|
| 编译器（Windows） | MinGW-w64 **8.1.0**（32 位） | 工具链限制见 AGENTS.md；`__cplusplus == 201703L` |
| 编译器（Linux CI） | GCC 11+ / Ninja | `ubuntu-22.04`，P1 headless 验证 |
| 编译器（Windows CI） | MSYS2 MINGW64 / Ninja | `windows-latest`，补充回归；本地仍按 MinGW 8.1 32 位验收 |
| CMake | ≥ 3.20 | 构建系统 |
| C++ 标准 | C++17 | 全局强制 |
| Qt（可选） | 6.2.4（`D:\Qt\6.2.4`）/ 系统 Qt6 | Windows M3 Qt 桥 / Linux Qt 侧 dual-run |

> ⚠️ **PATH 陷阱**：本机 PATH 中可能有多个 g++（如 Strawberry 4.9.2 太旧不支持 C++17）。务必让 CMake 使用 `C:\mingw64\bin\c++.exe`。

## 3. 编译与运行

### 3.1 首次配置

```powershell
cd D:\crisp

# 方式 A：PATH 中已是正确的 MinGW 8.1
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release

# 方式 B：显式指定编译器（推荐，避免 PATH 干扰）
cmake -S . -B build -G "MinGW Makefiles" -DCMAKE_BUILD_TYPE=Release `
      -DCMAKE_CXX_COMPILER=C:/mingw64/bin/c++.exe
```

### 3.2 编译

```powershell
cmake --build build --parallel 2
```

> `--parallel 2`：MinGW 8.1 是 32 位编译器，并行度 >2 可能 OOM（AGENTS.md 强制）。

### 3.3 Linux headless（P1）

```bash
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCRISP_RHI_D3D11=OFF -DCRISP_RHI_OPENGL=OFF
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
```

非 Windows 配置会自动生成 `build/CTestCustom.cmake`，把 Qt 设为 `offscreen` 平台插件，
并设置 `EGL_PLATFORM=surfaceless` / `LIBGL_ALWAYS_SOFTWARE=1`。P1 的 core-only
配置（`CRISP_RHI_OPENGL=OFF`）不注册 GPU/Win32 目标；B 阶段新增 Linux EGL
headless 后端与 `rhi_gl_tests`（headless 配置不注册 `rhi_gl_present_tests`；X11
窗口 present 由独立 `linux-gl-present` job 覆盖）。详见
`docs/portability/02-linux-gl-backend.md`（rev.4 + B1-B4 + A 阶段 X11 present，
**DEPLOYED_OK**；CI/Portable/Quality #28 与 #43 全绿，no-skip 门禁生效）。

质量 CI：`.github/workflows/quality.yml` 提供 ASan/UBSan、GCC/Clang × Debug/Release
矩阵和 5 次重复测试；Portable 的 `linux-gl` job 与 Quality repeat job 另对
`dual_run_qt` / `dual_run_bridge` / `dual_compare` 做 3x/5x 重复门禁，
并使用 `--no-tests=error` 防止空跑。core-only `linux-headless` job 保留全量 ctest
与失败日志 dump，不重复 dual 目标。结果以 GitHub Actions 日志为准。
规范见 `docs/quality/01-p2-quality-hardening.md` 与
`docs/event-system/05-qt-bridge.md` rev.6。

GPU CI：`.github/workflows/ci.yml` 在 core-only `build` job 之外新增 `gpu-d3d11`
（HARDWARE→WARP 回退）与 `gpu-opengl` 两个独立 job，分别构建并运行 D3D11 / GL
像素与 present 目标；无设备时按 77-skip，跳过目标由 `ci/ci_step.sh` 以 `::notice::`
输出。规范见 `docs/quality/02-p3-gpu-ci-coverage.md`。

分配与长稳门禁：`rhi_tests` 对 Null/Ref 稳态路径（含 RHI7 sRGB 编码）做零堆分配
断言，并以 256 次格式切换验证状态不漂移；由既有 `--repeat until-fail:5` 放大。
规范见 `docs/quality/03-p3-allocation-and-longrun.md`。

确定性回归门禁与 vs Qt 微基准：`event_tests` 的 `perf_gate_*` 用例对 `send` /
`broadcast` 热路径断言机器无关计数（零分配、零 payload 拷贝/移动、回调与 trace
精确计数、不触发 COW 重发布），CI 不做任何耗时断言。可选的本地 vs Qt 微基准
`bench_event_vs_qt` 由 `-DCRISP_BUILD_BENCHMARKS=ON` 按需构建（默认 OFF，不注册
CTest，需 Qt6），仅打印配对中位数并以调用次数做确定性校验。规范见
`docs/quality/04-vs-qt-microbench-and-regression-gate.md`。

构建产物：
- `build/src/event/libcrisp_event.a` — 事件库（静态）
- `build/src/thread/libcrisp_thread.a` — 多线程库（静态）
- `build/src/ui/libcrisp_ui.a` — UI 库（静态）
- `build/src/rhi/libcrisp_rhi.a` — RHI 库（静态）
- `build/tests/event/event_tests.exe` — 事件单元测试
- `build/tests/thread/thread_tests.exe` — 多线程单元测试
- `build/tests/ui/ui_tests.exe` — UI 单元测试
- `build/tests/rhi/rhi_tests.exe` / `rhi_d3d11_tests.exe` — RHI 单元测试
- `build/examples/event_demo/event_demo.exe` — 示例程序（事件系统）
- `build/examples/thread_demo/thread_demo.exe` — 示例程序（多线程）
- `build/examples/ui_demo/ui_demo.exe` — 示例程序（UI 控件）
- `build/examples/qt_bridge_demo/qt_bridge_demo.exe` — 示例程序（Qt 桥，仅 Qt6）

### 3.3 运行单元测试

```powershell
ctest --test-dir build --output-on-failure
# 或直接运行（event 核心测试）
.\build\tests\event\event_tests.exe
# 或直接运行（thread 多线程测试）
.\build\tests\thread\thread_tests.exe
# 或直接运行（Qt 桥测试，需 Qt6 已配置）
.\build\tests\bridge\bridge_tests.exe
```

当前测试全绿（ctest **18/18**，2026-11-29 C 回写实测；`rhi_tests` 另做 `--repeat until-fail:5` 全绿）：`event_tests` 55（M1-M4 + E1 flat-map）+ `thread_tests` 58（MT1-MT3 37 + MT4 20 + P1 线程 ID 回归 1）+ `ui_tests` 133（UI1-UI6 全链路）+ `ui3_platform_tests` 11 + `ui3_qt_mapper_tests` 7 + `rhi_tests` 74（含 RHI7 黄金表 / G1-sRGB 与 C 零分配 / 长稳用例）+ `rhi_d3d11_tests` 11（含 D3D11 sRGB G1 对照）+ `rhi_gl_tests` 27（含 GL sRGB G1 对照，无 GL 3.3 时 skip）+ `rhi_gl_present_tests` 11（含 RHI7 sRGB 镜像，无 GL/无桌面时 skip）+ `qt_bridge_tests` 30 + `ui6_builder_tests` 15 + `ui6_golden_tests` 2 + O4 控件树级双跑 3 项 + M3/M4 dual 双跑 3 项。测试数量口径以本节与 `docs/status.md` 为准（共 18 个 `add_test` 目标）。

### 3.4 运行示例

```powershell
# 事件系统示例（M1 同步分发 + M2 异步循环/定时器/trace）
.\build\examples\event_demo\event_demo.exe

# 多线程示例（MT1-MT3：线程池/Future/并行算法/任务完成回传）
.\build\examples\thread_demo\thread_demo.exe

# UI 控件示例（UI1-UI5：对象树/布局/焦点链/离屏绘制/语义事件）
.\build\examples\ui_demo\ui_demo.exe

# Qt 桥示例（需 Qt6 已配置；Qt 事件捕获进 CRISP 循环 + postToQt 回投）
.\build\examples\qt_bridge_demo\qt_bridge_demo.exe
```

示例演示完整链路：

- **event_demo**：`send` 分发、过滤器拦截、观察者 pre/post、trace 记录；`post` 投递、`CtEventLoop` 排空、`CtTimerEventSource` 定时注入
- **thread_demo**：`CtThreadPool` 提交/取消、`CtFuture` 等待与结果、`CtParallel::map/filter/reduce` 并行算法、`CtTaskEventBridge` 把任务完成事件回传到 UI 线程事件循环
- **ui_demo**：`CtWidgetBase` 对象树 + `CtBoxLayout` 布局 + `CtFocusChain` 焦点链 + 合成鼠标/键盘输入驱动 `onClick`/`onTextChanged`/焦点语义事件 + `CtPainter` 离屏绘制
- **qt_bridge_demo**（Qt6 可选）：`CtQtEventSource` 捕获 Qt 事件 → 强类型载荷注入 CRISP 循环；`postToQt` 从 CRISP 回投 Qt 事件

### 3.5 干净重建（可选）

```powershell
cmake --build build --parallel 2 --clean-first
```

### 3.6 安装与下游集成（find_package）

`event` / `thread` / `ui` / `rhi` 四个子系统均以 CMake package 形式导出（组件名与导入目标 `crisp::event` / `crisp::thread` / `crisp::ui` / `crisp::rhi`）。`ui` / `rhi` 的平台链接依赖在 `CRISPBuildOptions.cmake` 中记录并由 `CRISPConfig.cmake` 通过 `find_dependency` 解析；例如 `find_package(CRISP REQUIRED COMPONENTS event thread ui rhi)`，或独立包 `find_package(crisp-ui)` / `find_package(crisp-rhi)`。

安装到自定义前缀（推荐放在工程外，例如 `D:\crisp-install`）：

```powershell
cmake --install build --prefix D:\crisp-install
```

安装内容包括头文件（`include/event`、`include/thread`）、静态库（`lib/libcrisp_event.a`、`lib/libcrisp_thread.a`）以及 CMake 包配置（`lib/cmake/CRISP`、`lib/cmake/crisp-event`、`lib/cmake/crisp-thread`）。

下游工程用 `find_package(CRISP REQUIRED COMPONENTS event thread)` 引入（同样建议显式指定 MinGW 8.1 编译器以避开 §2 的 PATH 陷阱）：

```cmake
cmake_minimum_required(VERSION 3.20)
project(my_app LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(CRISP REQUIRED COMPONENTS event thread)
add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE crisp::event crisp::thread)
```

```powershell
cmake -S . -B build -G "MinGW Makefiles" `
      -DCMAKE_CXX_COMPILER=C:/mingw64/bin/c++.exe `
      -DCMAKE_PREFIX_PATH=D:/crisp-install
cmake --build build --parallel 2
.\build\my_app.exe
```

最小 `main.cpp`（事件分发 + 并行归约，验证两组件均可用）：

```cpp
#include <cstdio>
#include <memory>
#include <vector>
#include "event/ct_dispatcher.h"
#include "event/ct_receiver.h"
#include "thread/ct_parallel.h"
#include "thread/ct_thread_pool.h"

struct Ping { int value = 0; };
CRISP_EVENT_TYPE(Ping, "Ping");
using PingSet = crisp::event::CtEventSet<Ping>;

class CtListener : public crisp::event::CtReceiver {
public:
    int last = 0;
    void onPing(crisp::event::CtEvent<Ping>& ev) {
        last = ev.payload().value;
        ev.accept();
    }
};

int main() {
    auto dispatcher = std::make_shared<crisp::event::CtDispatcher<PingSet>>();
    auto listener = crisp::event::createReceiver<CtListener>();
    auto token = dispatcher->addHandler<Ping>(
        listener, [&](crisp::event::CtEvent<Ping>& ev) { listener->onPing(ev); });
    crisp::event::CtEvent<Ping> ev(Ping{42});
    dispatcher->send(listener, ev);

    crisp::thread::CtThreadPool pool;
    pool.start(2);
    std::vector<int> data{1, 2, 3, 4};
    const int sum = crisp::thread::CtParallel::reduce(
        pool, data.begin(), data.end(), 0,
        [](int a, int b) { return a + b; });
    std::printf("event=%d thread_sum=%d\n", listener->last, sum);
    return (listener->last == 42 && sum == 10) ? 0 : 1;
}
```

成功时输出 `event=42 thread_sum=10`。也可只请求单个组件：`find_package(CRISP REQUIRED COMPONENTS event)` 或 `find_package(crisp-thread REQUIRED)`（独立包配置）。上述命令已在 MinGW 8.1 + CMake 3.30 实测通过。

## 4. 库设计原理与目的

### 4.1 为什么重写 Qt 事件系统

Qt 事件系统（`QEvent` + `QCoreApplication::notify`）的痛点（详见 `docs/event-system/02`）：

1. **伪类型系统**：`QEvent::Type` 是 int 枚举，分发靠 `static_cast` + 运行时 switch，类型错误运行期才暴露。
2. **调试困难**：事件流转是黑盒，无内置轨迹。
3. **所有权手工管理**：`deleteLater()` 延迟删除、事件所有权转移靠约定。
4. **notify 上帝函数**：全局分发逻辑集中，难以扩展与测试。

### 4.2 设计六原则（AGENTS.md 强制）

| 原则 | 落地 |
|------|------|
| **类型安全第一** | `CtEvent<T>` 强类型；`CtEventSet<Ts...>` 闭合类型域；`static_assert` 编译期三重防线，杜绝"再 cast" |
| **可观测性内置** | `CtTrace` 无锁环记录 6 相位（dispatch/filtered/delivered/observed/queued/dropped），trace 是一等公民 |
| **所有权明确** | `CtReceiver` 必须 `shared_ptr` 持有；dispatcher 表存 `weak_ptr`；`CtHandlerToken` RAII 注销 |
| **线程规则显式** | `CtThreadAffinity` 记录创建线程 + 断言；`post` 路由到接收者归属线程，不做运行时碰运气 |
| **热路径零堆分配** | `std::variant` 值语义存储；COW 快照；测试用 `operator new` 计数器验证 send/broadcast 零分配 |
| **无代码生成** | 纯 C++17 + CMake，无 moc/qmake；`CRISP_EVENT_TYPE` 宏只是普通预处理器展开 |

### 4.3 核心概念映射（Qt → CRISP）

| Qt 部件 | CRISP 替代 | 现代 C++ 特性 |
|---------|-----------|----------------|
| `QEvent` + `QEvent::Type` int 枚举 | `CtEvent<T>` | 类模板 + `CtEventTraits<T>` 编译期特化 |
| `QObject::event()` / `notify()` 上帝函数 | `CtDispatcher<EventSet>` | `std::variant` + `std::visit` 穷尽匹配 |
| 事件过滤器 | `CtFilter<T>` | `std::function` 类型擦除 |
| 信号槽连接 | `CtHandler<T>` + `CtHandlerToken` | `std::shared_ptr`/`weak_ptr` + RAII |
| `QCoreApplication::postEvent/sendEvent` | `post/postTo/send/broadcast` | 归属显式化 + 擦除边界 |
| `QThread::exec()` 每线程事件循环 | `CtEventLoop` + `CtQueue` | `std::condition_variable` + `thread_local` |
| `QAbstractEventDispatcher` / `QTimer` | `CtEventSource` / `CtTimerEventSource` | 模板化源（方案 A） |
| Qt 黑盒调试 | `CtTrace` | 无锁 SPSC 环形缓冲（`std::atomic` 内存序） |

### 4.4 分层架构

```
应用层      （业务代码：CtReceiver 子类 + 业务事件）
   ↓ 只依赖核心层
核心层      （crisp::event：纯 C++17，可独立编译测试）
   ↓ 只经 CtEventLoop
平台层      （CtEventSource：注入 CtQueue，绝不接触接收者/分发器）
```

关键规则：
- 核心层**绝不依赖**应用层/平台层。
- `CtEventLoop` 是连接队列→分发器的**唯一**场所。
- `CtEventSource` 只向 `CtQueue` 注入事件。

### 4.5 演进里程碑

**事件系统（crisp::event）**

| 里程碑 | 内容 | 状态 |
|--------|------|------|
| M0 | 架构 + 接口规范定稿（`04-event-system-redesign.md`） | ✅ |
| M1 | 同步核心：强类型事件、COW 分发器、无锁 trace | ✅ 39 测试全绿 |
| M2 | 异步核心：队列、事件循环、事件源、post/postTo | ✅ 39 测试全绿 |
| M3 | Qt 桥（可选）：`QtEventBridge` 适配器 + 双跑验证 | ✅ 30 测试全绿（含 dual 双跑字节比对） |
| M4 | 类型化翻译：`CtMousePayload`/`CtKeyPayload` 强类型载荷（06-m4 已落地）+ 事件加固 E1 flat-map | ✅ 类型化翻译与 E1 flat-map 已落地（`docs/event-system/08` rev.1 `DEPLOYED_OK`）；对象池 / `CtOpaqueEvent` 无真实需求降级 |

**多线程子系统（crisp::thread）**

| 里程碑 | 内容 | 状态 |
|--------|------|------|
| MT0 | 调研文档（01-03：Qt 多线程架构/痛点/重写方案） | ✅ 过架构审查 PASS |
| MT1 | `CtThread` RAII + `CtThreadPool` + `CtTask<T>`（侵入式优先队列、协作取消、任务轨迹） | ✅ 过审计/审查，测试全绿 |
| MT2 | `CtFuture<T>` + 线程→事件回传桥（任务完成 → `postTo` 目标线程事件循环） | ✅ 过审计/审查，测试全绿 |
| MT3 | `CtParallel::map/filter/reduce`（自研分块，确定性保序） | ✅ 过审计/审查，测试全绿 |
| MT4 | work-stealing 队列 / `CtPromise<T>`（可选） | ✅ 已落地（rev.6 `DEPLOYED_OK`：本地队列 + 尾端 steal + 显式 promise；20 次 thread_tests 稳定） |

> 多线程子系统设计文档：`docs/threading/`（01 架构调研 / 02 痛点 / 03 重写方案 / 04 MT4 规范 / README 索引）。

**UI 控件子系统（crisp::ui）**

| 里程碑 | 内容 | 状态 |
|--------|------|------|
| UI0 | 调研文档（01-03：Qt GUI 架构/痛点/重写方案） | ✅ 过架构审查 PASS |
| UI1 | 核心基座：`CtWidgetBase` 对象树 + 脏区 + 轨迹 + 输入载荷下放核心层 | ✅ 过审计/审查，测试全绿 |
| UI2 | 绘制基元：`CtPainter` + `CtPaintBackend`（PixelBuffer）+ 脏区合批 | ✅ 过审计/审查，测试全绿 |
| UI3 | 平台窗口双模式：Win32 原生 + Qt 宿主 + 输入全链路 + GDI 后端 | ✅ 过审计/审查，测试全绿（含 ui3_platform/ui3_qt_mapper） |
| UI4 | 基础控件集 + 布局 + 焦点链（`CtLabel`/`CtPushButton`/`CtLineEdit` + `CtBoxLayout`） | ✅ 已落地 |
| UI5 | 样式系统（`CtStyle`/`CtBasicStyle` 三原色集 + 控件绘制委托） | ✅ 已落地 |
| O4 | 控件树级完整双跑（Win32 vs Qt 宿主字节一致） | ✅ 已落地 |
| UI6 | 扩展控件（`CtCheckBox`/`CtScrollBar`/`CtComboBox`）+ `tools/ui6_builder` 离线声明式 UI 工具 | ✅ 已落地（审计+审查修复完成；构建期无代码生成） |

> UI 控件子系统设计文档：`docs/ui/`（01 架构调研 / 02 痛点 / 03 重写方案 / 04 UI1 / 05 UI2 / 06 UI3 / 07 UI4 / 08 UI5 / 09 O4 / 10 UI6 / 11 RHI / 12 RHI4 OpenGL / README 索引）。
> 现状总览（模块 / 技术栈 / 对比 Qt 提升）：[docs/status.md](docs/status.md)。

**RHI 渲染层（crisp::rhi）**

| 里程碑 | 内容 | 状态 |
|--------|------|------|
| RHI1a | `CtRenderDevice` / Null 捕获 / Ref 参考光栅 / 实心合批 / `CtRhiTrace` | ✅ 审计+审查修复完成，测试全绿 |
| RHI1b | `CtGlyphAtlas` 两页 + 文本批 | ✅ 审计+审查修复完成，测试全绿 |
| RHI2 | D3D11 离屏渲染，与 Ref 逐像素一致 | ✅ 审计 CONDITIONAL→PASS、审查 CONDITIONAL 已落地 |
| RHI3 | D3D11 窗口交换链 present + resize（经典 `Present`/DISCARD） | ✅ 同上，真机 5/5 稳定 |
| RHI4a | OpenGL 3.3 core 离屏后端：loader/context/设备骨架/实心路径 | ✅ 已落地（审计+审查修复完成，GL vs Ref 像素一致） |
| RHI4b | 纹理路径 + R8 行距零拷贝 + 端到端 | ✅ 已落地（端到端 GL vs PixelBuffer/D3D11 一致，RHI4 `DEPLOYED_OK`） |
| RHI5 | GL 窗口 present（WGL drawable 切换 / Linux X11/EGL + 1-v 镜像 + 真实窗口校验） | ✅ 已落地（`docs/ui/13` rev.6，`DEPLOYED_OK`） |
| RHI7 | sRGB framebuffer（确定性 CPU 编码 + G1-sRGB，`docs/ui/15`） | ✅ 已落地（`DEPLOYED_OK`；旧 G1 UNORM 用例零修改仍全绿） |
| RHI 后续 | MSAA / D3D12 / Vulkan | ⬜ 可选（sRGB 已由 RHI7 落地） |

> RHI 架构规范：`docs/ui/11-rhi-architecture.md`（rev.9）、`docs/ui/12-rhi4-opengl-architecture.md`（rev.9）、`docs/ui/13-rhi5-window-presentation.md`（rev.6）、`docs/ui/14-rhi6-multi-window-and-shared-vb.md`（rev.1）与 `docs/ui/15-rhi7-srgb-framebuffer.md`（rev.2）。

## 5. 目录结构

```
crisp/
├── AGENTS.md            # 项目编码规范（强制）
├── CMakeLists.txt       # 顶层构建
├── docs/
│   ├── status.md        # 现状总览（模块/技术栈/对比 Qt 提升）
│   ├── style-guide.md   # 风格细则
│   ├── qt6-xml-ui-and-event-system.md  # Qt 调研
│   ├── event-system/    # 事件系统设计文档（01-08）
│   ├── threading/       # 多线程子系统设计文档（01-04 + README）
│   └── ui/              # UI + RHI 设计文档（01-12 + README）
├── src/
│   ├── event/           # crisp::event 库源码（纯 C++17，无 Qt 依赖）
│   ├── thread/          # crisp::thread 库源码（纯 C++17，无 Qt 依赖）
│   ├── ui/              # crisp::ui 库源码（纯 C++17 核心 + platform/ 平台层）
│   │   └── platform/    # Win32/Qt 宿主平台层（if(WIN32)/if(Qt6_FOUND) 条件编译）
│   ├── rhi/             # crisp::rhi 库源码（Null/Ref/D3D11 后端 + 核心抽象）
│   └── bridge/          # M3 Qt 桥（仅 Qt6 存在时编译）
├── tests/
│   ├── event/           # 单元测试（手写 test double，无 mock）
│   ├── thread/          # 多线程单元测试（MT1-MT4）
│   ├── ui/              # UI 单元测试 + platform/ 平台冒烟 + dual/ 双跑
│   ├── rhi/             # RHI 单元测试（核心 + D3D11 像素比对）
│   └── bridge/          # Qt 桥测试 + dual 双跑验证
├── examples/
│   ├── event_demo/      # 演示程序：事件系统（M1 同步 + M2 异步）
│   ├── thread_demo/     # 演示程序：多线程（线程池/Future/并行/回传桥）
│   ├── ui_demo/         # 演示程序：UI 控件（对象树/布局/焦点/绘制）
│   └── qt_bridge_demo/  # 演示程序：Qt 桥（仅 Qt6 存在时编译）
└── tools/
    └── ui6_builder/     # 离线 DSL 工具 + 已提交 golden C++ 头 + 一致性测试
```

## 6. 项目规则速览（详见 AGENTS.md）

- 类/结构体 `Ct` 前缀；枚举值 `k` 前缀；成员 `m_` 前缀；方法 `lowerCamelCase()`。
- 源码 UTF-8 无 BOM、LF 行尾、**禁止非 ASCII 字符**。
- 禁用 `std::filesystem`（MinGW 8.1 的 libstdc++ bug）。
- 禁止 mock 框架；测试用手写 test double。
- 提交消息：`feat:/fix:/refactor:/docs:/test:/build:/chore:/perf:/revert:` 前缀，纯 ASCII。

## 7. 版本政策

版本号遵循语义化版本（MAJOR.MINOR.PATCH），并按**里程碑快照**而非日历发布；标签只代表已发布的 API 与可消费边界。

| 标签 | 日期 | 语义 |
|------|------|------|
| `v0.1.0` | 2026-12-19 | 预 1.0：`event` / `thread` 两个子系统可作为 installable CMake package 被下游 `find_package` 消费 |
| `v1.0` | 2026-12-26 | 四个子系统全部落地的**里程碑快照**（源码可用、本地与 CI 全绿，含文档化的平台验证豁免），该**标签**发布时仅 `event` / `thread` 导出 installable package；后续 `main` 已补齐 `ui` / `rhi` 的 installable package 导出（见 §3.6） |

**已发布标签之后的版本约束**：

- `v1.0` 之后**不再回到 `v0.x`**。任何破坏性 API 变更（如 `CtEvent::accepted` 私有化）若需要发布，只能进入下一个 MAJOR（`v2.0`），且以**非破坏性增量**优先——把破坏性改动延后到能一次交付「四个子系统全部 build-free」的 `v2.0`。
- 历史设计文档与提交消息中出现的「v0.2.0 API break」是 `v1.0` 打标签前的旧计划编号，**不表示 `v1.0` 之后会发布 `v0.2.0`**；以本表与 `v1.0` 实际标签内容为准（`v1.0` 中 `CtEvent::accepted` 仍为公有成员）。
- `v1.x` 补丁/次版本（若有）只做非破坏性加固；`ui` / `rhi` 的 installable CMake package 已在 `main` 落地（全子系统 build-free 消费）；`v2.0` 将收纳累积的破坏性 API 变更与工具链升级。
