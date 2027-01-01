# CRISP 现状总览（2026-11-29，C 分配与长稳回写）

> 本文档是 CRISP 项目的**现状快照**：当前改造的模块、各模块技术栈、对比 Qt 的提升。随里程碑推进持续更新。
> 项目目标：用现代 C++（C++17）实现自研 GUI/应用框架，参考 Qt 成熟设计思想，不依赖 moc/qmake 构建期代码生成。内部长期动机见 `AGENTS.md`。

---

## 1. 改造总览

| 子系统 | 命名空间 | 对标的 Qt 模块 | 里程碑 | 状态 |
|--------|---------|----------------|--------|------|
| 事件系统 | `crisp::event` | `QCoreApplication` 事件分发 / `QEvent` / `QTimer` / `QAbstractEventDispatcher` | M1-M4 + E1 | ✅ 全部落地（E1 flat-map 加固完成） |
| 多线程 | `crisp::thread` | `QThread` / `QThreadPool` / `QFuture` / `QtConcurrent` | MT1-MT4 | ✅ 全部落地（MT4 work-stealing + `CtPromise<T>` rev.6 `DEPLOYED_OK`） |
| UI 控件 | `crisp::ui` | `QWidget` / `QPainter` / `QStyle` / `QLayout` / QPA 平台窗口 | UI1-UI6 + O4 | ✅ 全部落地（含控件树级双跑） |
| Qt 桥 | `crisp::event`（bridge 层） | 无（兼容层） | M3/M4 | ✅ 双跑验证通过 |

**代码量**：`src/` 5 个库（event / thread / ui / rhi / bridge）+ `src/ui/platform/` 平台层 10 文件 + `tools/ui6_builder/` 离线 DSL 工具与已提交 golden 头；`tests/` 41 个测试 TU + dual 后端；ctest **18/18** 全绿（2026-11-29 C 回写实测；含 RHI 核心 / D3D11 / OpenGL / OpenGL-present 四套测试目标，thread_tests 58 用例，`rhi_tests` 74 用例）。

---

## 2. 事件系统（crisp::event）— M1-M4 ✅

### 2.1 技术栈

| 技术 | 用途 |
|------|------|
| C++17 类模板 | `CtEvent<T>` 强类型事件 |
| `std::variant` + `std::visit` | `CtEventSet<Ts...>` 闭合事件域、穷尽分发 |
| `CtEventTraits<T>` 特化（`CRISP_EVENT_TYPE` 宏） | 编译期事件类型注册（纯宏展开，无 moc） |
| `std::shared_ptr` / `std::weak_ptr` | `CtReceiver` 所有权 + 分发表弱引用 |
| `std::condition_variable` + `thread_local` | `CtQueue` 等待 / `CtEventLoop` 每线程循环 |
| 无锁 SPSC 环形缓冲（`std::atomic`） | `CtTrace` 可观测性（6 相位：kQueued/kDelivered/kDropped/...） |
| `std::chrono` | 事件时间戳、定时器 |

### 2.2 模块构成

| 模块 | 职责 |
|------|------|
| `CtEvent<T>` / `CtEventSet<Ts...>` | 强类型事件 + 闭合事件域（编译期校验） |
| `CtDispatcher<EventSet>` | 分发器：`std::visit` 穷尽匹配，杜绝 int 枚举 + static_cast |
| `CtReceiver` / `CtHandler<T>` / `CtFilter<T>` | 接收者 / 处理器 / 过滤器（`std::function` 类型擦除） |
| `CtHandlerToken` | RAII 处理器注销 |
| `CtQueue` / `CtEventLoop` | 异步队列 + 每线程事件循环 |
| `CtEventSource` / `CtTimerEventSource` / `CtWin32EventSource` | 平台事件源抽象（轮询模型） |
| `CtTrace` | 内置可观测性（无锁轨迹环） |
| `CtThreadAffinity` | 线程归属显式化（创建线程记录 + 断言） |

### 2.3 对比 Qt 的提升

| Qt 痛点 | CRISP 对策 | 提升 |
|---------|-----------|------|
| `QEvent::Type` int 枚举 + `static_cast` 还原，类型错误运行期才暴露 | `CtEvent<T>` + `CtEventSet` 编译期校验 + `std::visit` 穷尽 | **类型安全**：错误编译期暴露，杜绝"再 cast" |
| 事件流转黑盒、调试靠打点 | `CtTrace` 无锁环记录 6 相位轨迹 | **可观测性内置**：trace 是一等公民 |
| `deleteLater()` 所有权靠约定 | `shared_ptr` 对象 + `weak_ptr` 分发表 + RAII token | **所有权明确**：无手工 delete |
| 跨线程投递靠运行时碰运气 | `CtThreadAffinity` + `post/postTo` 显式路由 | **线程规则显式**：跨线程是"类型不同"的操作 |
| 高频路径（鼠标移动）堆分配 | `std::variant` 值语义 + 强类型 push 零分配 | **热路径零堆分配**（测试断言验证） |
| moc/qmake 代码生成 | 纯 C++17 + CMake | **无代码生成**：可独立编译测试 |

---

## 3. 多线程子系统（crisp::thread）— MT1-MT4 ✅

### 3.1 技术栈

| 技术 | 用途 |
|------|------|
| `std::thread` / RAII | `CtThread` 生命周期管理 |
| 侵入式优先队列 | `CtTaskQueue`（优先级 + FIFO，零分配入队） |
| `std::future` 语义自研（`CtFuture<T>`） | 可取消异步结果 |
| `std::chrono` | 超时 / 取消窗口 |
| 模板 + 结构化绑定 | `CtParallel::map/filter/reduce` 确定性保序分块 |
| `postTo` 路由表（复用事件系统） | 线程 → 事件回传桥（`CtTaskEventBridge`） |
| per-worker 本地队列 + 尾端 steal（MT4） | 批 detach/attach 摊薄全局锁，空闲 worker 帮助繁忙 worker |
| `CtPromise<T>` + generation 轮询（MT4） | 外部兑现结果接入 future；规避 MinGW-w64 8.1 winpthread CV 死锁 |

### 3.2 模块构成

| 模块 | 职责 | 替代 |
|------|------|------|
| `CtThread` | RAII 线程封装（生命周期/退出） | `QThread` |
| `CtThreadPool` | 线程池（优先级队列、超时回收） | `QThreadPool` |
| `CtTask<T>` / `CtFuture<T>` | 强类型任务 + 可取消 Future | `QRunnable` / `QFuture` |
| `CtParallel::map/filter/reduce` | 并行算法（确定性保序） | `QtConcurrent` |
| `CtTaskEventBridge` | 任务完成 → 回投目标线程事件循环 | 无对应（Qt 需手动 queue） |
| `CtSchedulingPolicy` / `CtSchedulingStats` | 共享队列 vs work-stealing 策略 + 可观测计数 | `QThreadPool` 无对应 |
| `CtPromise<T>` | 任意线程兑现 value/exception/cancel 接入 future 管线 | `QPromise` / 外部 `QFutureInterface` |

### 3.3 对比 Qt 的提升

| Qt 痛点 | CRISP 对策 | 提升 |
|---------|-----------|------|
| `QRunnable` 无返回值、结果靠成员字段 + 互斥 | `CtTask<T>` 强类型返回值 + `CtFuture<T>` | **类型安全**：无类型擦除 |
| `QThreadPool` 生命周期手工管理 | RAII + 超时回收 + 显式 shutdown | **所有权明确** |
| 线程完成回调跨线程投递繁琐 | `CtTaskEventBridge`：完成 → `postTo` 目标线程事件循环 | **线程规则显式**：回传桥一等公民 |
| `QtConcurrent` 结果顺序不确定 | 自研分块 + 确定性保序 | **确定性**：结果序可预期 |
| `QThreadPool` 单共享队列锁竞争 / 无外部兑现结果 | work-stealing 本地队列 + `CtPromise<T>` | **吞吐与表达力**：批 detach 摊薄锁，回调式结果可接入 future |

---

## 4. UI 控件子系统（crisp::ui）— UI1/UI2/UI3 ✅

### 4.1 技术栈

| 技术 | 用途 |
|------|------|
| C++17 值类型 | `CtRect`/`CtRegion`/`CtColor`/`CtSize`/`CtFont`（POD 值语义） |
| `std::u16string` / `std::u16string_view` | 文本（零 Qt 依赖，UTF-16） |
| `std::variant` | `CtInputMapperResult`（映射结果编译期穷尽判别） |
| `std::chrono::steady_clock` | 输入事件时间戳（双击窗口） |
| `std::shared_ptr` | `CtWidgetBase` 对象树所有权 |
| GDI（Win32）/ PixelBuffer | 双绘制后端（`CtPaintBackend` 抽象） |
| 平台事件源模板 | `CtWin32EventSource<CtUiEventSet>` / `CtQtHostEventSource<CtUiEventSet>` |

### 4.2 模块构成（按里程碑）

| 里程碑 | 模块 | 内容 |
|--------|------|------|
| UI1 | `CtWidgetBase` / `CtWidgetTrace` / `CtWidgetState` | 对象树 + 脏区 + 轨迹 + 输入载荷下放核心层 |
| UI2 | `CtPainter` / `CtPaintBackend` / `CtPaintBackendPixelBuffer` / `CtBackingStore` | 记录式绘制 + 像素缓冲后端 + 脏区合批 |
| UI3 | `ct_input_mapper` / `CtWin32EventSource` / `CtQtHostEventSource` / `CtPlatformWindow` / `CtPaintBackendGdi` | 平台输入全链路（双模式：Win32 原生 + Qt 宿主）+ GDI 后端 |
| UI4 | `CtLabel` / `CtPushButton` / `CtLineEdit` / `CtBoxLayout` / `CtFocusChain` | ✅ 已落地（07 架构规范） |
| UI5 | `CtStyle` / `CtBasicStyle` 三原色集 + 控件绘制委托 | ✅ 已落地（08 架构规范） |
| O4 | 控件树级完整双跑（Win32 vs Qt 宿主字节一致） | ✅ 已落地（09 收尾文档） |
| UI6 | `CtCheckBox` / `CtScrollBar` / `CtComboBox` + 新语义载荷 + `tools/ui6_builder` 离线声明式 UI 工具 | ✅ 已落地（10 架构规范；构建期无代码生成） |

### 4.3 对比 Qt 的提升

| Qt 痛点 | CRISP 对策 | 提升 |
|---------|-----------|------|
| P1 巨型 `event()` switch + int 枚举 + static_cast | typed 事件 + `CtDispatcher` 穷尽分发（复用事件系统） | **类型安全**：编译期校验 |
| P4 绘制全量重绘 | `markDamage(rect)` 脏区聚合 + 合批 + 只绘脏区 | **性能**：高频更新只绘脏区 |
| P5 控件所有权手工管理 | `shared_ptr` 对象树 + RAII | **所有权明确** |
| P6 无内置可观测性 | `CtTrace` 记录控件创建/销毁/绘制/焦点 | **可观测性内置** |
| 输入映射分散在各控件 | `ct_input_mapper` 唯一受控点（双模式共用同一映射边界） | **单点映射**：控件层零平台依赖，双跑可对比 |
| Qt 消息泵与事件循环割裂 | Win32 消息泵 = `CtEventSource`（轮询模型，无第二套消息泵） | **统一模型**：平台源注入 CtQueue |
| 绘制命令即发即画 | 记录式命令批（`CtPaintCmd` 值语义零分配）+ 后端回放 | **热路径零分配** + 后端可替换（Pixel/GDI） |

---

## 5. Qt 桥（M3/M4）— ✅

### 5.1 技术栈

| 技术 | 用途 |
|------|------|
| Qt 6.2.4（Core/Gui/Widgets） | 仅桥层依赖（核心库零 Qt） |
| QObject 事件过滤器 | 捕获 Qt 事件（克隆入缓冲） |
| `std::variant`（`CtQtTypedPayload`） | 桥翻译产物（三成员闭合） |
| 双跑验证（dual_run） | 同一业务逻辑跑 Qt 原生 vs 桥接后端，字节比对 |

### 5.2 职责

- `CtQtEventPayload`：原始 QEvent 的 RAII 封装（所有权转移）
- `CtQtTranslatorTable`：QEvent::Type → CRISP 载荷的映射表（int 枚举唯一受控点）
- `CtQtEventSource<EventSet>`：Qt 事件泵（processEvents + 过滤器）
- `CtQtHostEventSource<CtUiEventSet>`：UI3 Qt 宿主模式（复用 M4 翻译器 → mapBridge* → 核心载荷）
- `postToQt`：CRISP → Qt 双向投递

### 5.3 对比 Qt 的提升

- **int 枚举受控**：`QEvent::Type` 只在桥层出现，CRISP 侧永远是强类型载荷。
- **双跑验证**：同一业务逻辑在 Qt 原生与桥接后端上字节一致运行，桥正确性可证明。

---

## 6. 平台层（src/ui/platform/）— UI3 ✅

> 共 10 个文件（6 个 .cpp TU + 对应 4 个 .h 声明头）。

| 文件 | 职责 |
|------|------|
| `ct_input_mapper_win32.cpp` | Win32 MSG → CtRawMsg → mapWin32*（含双击状态机） |
| `ct_input_mapper_bridge.cpp` | M4 桥载荷 → crisp::input（mapBridge*，Qt 宿主） |
| `ct_win32_event_source.cpp` | Win32 消息泵 = CtEventSource（PeekMessageW → mapper → 强类型 push） |
| `ct_qt_host_event_source.cpp` | Qt 宿主源（M4 翻译器 → mapBridge* → 强类型 push） |
| `ct_platform_window_win32.cpp` | Win32 原生窗口（RAII HWND，析构序 deactivate+detach） |
| `ct_paint_backend_gdi.cpp` | GDI 绘制后端（FillRect/DrawTextW/BitBlt + 线程守门） |

**关键设计**：
- 双模式**一个接口**（`CtPlatformWindow`），控件层零平台依赖。
- `ct_input_mapper` 是**唯一受控点**：Win32/Qt 双模式共用同一映射边界，控件层看到的载荷完全一致。
- 平台层按 `if(WIN32)` / `if(Qt6_FOUND)` 条件编译，核心库零 Qt/Win32 依赖。

---

## 7. 测试现状

| 套件 | 用例数 | 内容 |
|------|--------|------|
| `event_tests` | 55 | M1 同步 + M2 异步核心 + E1 flat-map 分发表（49 原有零修改 + 5 flat-map + 1 G3 COW） |
| `thread_tests` | 58 | MT1-MT3 37 + MT4 20（work-stealing 8 + `CtPromise<T>` 12；含 21 轮配对性能对比，墙钟仅打印）+ P1 线程 ID 回归 1 |
| `ui_tests` | 133 | UI1/UI2 + UI3 核心 mapper + UI4 控件/布局/焦点链 + UI5 样式 + UI6 扩展控件（状态机全路径、stretch 余数补偿黄金用例、焦点轨迹配对、同控件不同 style 像素对比、combo 展开态几何/命中/焦点收起、checkbox 命中区=绘制框） |
| `ui3_platform_tests` | 11 | Win32 消息映射 + 双击回归 + 平台窗口 + GDI 全链路 |
| `ui3_qt_mapper_tests` | 7 | Qt 桥映射 + 跨模式一致性 + 零分配 |
| `rhi_tests` | 74 | RHI1a/1b Null 捕获 / Ref 参考光栅 / atlas / paint backend / 像素比对 + RHI6 Null 多目标默认语义 + RHI7 转换黄金表 / Null+Ref format 钩子 / G1-sRGB / 格式守卫 + C 零分配与长稳（GPU 无关） |
| `rhi_d3d11_tests` | 11 | RHI2/3 D3D11 离屏像素一致 + 窗口交换链 present + RHI6 双窗口共享上传 + RHI7 D3D11 sRGB G1 对照 / staging 格式失效 / 格式守卫（无 GPU 时 skip） |
| `rhi_gl_tests` | 27 | RHI4a+4b OpenGL 3.3 core：引导/capabilities/GL vs Ref 像素一致/投影方向/scissor/帧严格性/资源校验/跨设备归属/零分配/引导零残留/I1；RHI4b 纹理路径/UV 象限/R8 行距零拷贝/持久目标/读回契约/GL vs PixelBuffer 端到端/GL vs D3D11；RHI7 GL sRGB G1 对照 / 格式守卫（无 GL 3.3 时 skip） |
| `rhi_gl_present_tests` | 11 | RHI5 GL 窗口 present P1-P6（离屏/非法 handle/真实窗口生命周期/默认帧缓冲镜像方向/尺寸不符/attach 零残留）+ RHI6 W2/W3/W4/W6/W7 + RHI7 sRGB present 镜像不变（无 GL/无桌面时 skip） |
| `qt_bridge_tests` | 30 | M3/M4 桥 + 翻译器 + 事件源 |
| `dual_run_qt` / `dual_run_bridge` / `dual_compare` | 3 | M3/M4 双后端字节比对 |
| `dual_run_ui_win32` / `dual_run_ui_qt` / `dual_ui_compare` | 3 | O4 控件树级双跑：同一控件树双模式字节一致（text/timestamp 排除） |
| `ui6_builder_tests` | 16 | 生成器三段（词法/语法/生成）+ U6-D8 确定性 + 非法 DSL 拒绝 + UTF-8 码点/引号内 #/递归深度/保留字 id + 黄金字节输出 + 已提交头一致性 |
| `ui6_golden_tests` | 2 | 已提交 golden 头编译 + 构建完整控件树（结构/id/文本/checked/items） |

**ctest 总计：18/18 通过（100%，2026-11-29 C 回写实测）**（注册来源：`tests/{event,thread,ui,rhi,bridge}/CMakeLists.txt` + `tools/ui6_builder/CMakeLists.txt`，共 18 个 `add_test`，含 `rhi_gl_tests` 与 `rhi_gl_present_tests`）。

---

## 8. 待办路线

> **状态术语**：`DEPLOYED_OK` 表示**实现完成 + 审计/审查 PASS + 全部适用 CI check 全绿、无豁免**。`DEPLOYED_OK_WITH_WAIVER`（含平台验证豁免）含义不同：代码与可运行的 CI 已绿，但**有明确的平台验证豁免项尚未在 CI 转绿**——不得解读为该平台能力已被 CI 覆盖，也不参与「CI 全绿」统计。具体见下表 W-UI 行与 `ci/wayland-egl-setup.md`。

| 里程碑 | 内容 | 状态 |
|--------|------|------|
| UI6 | 扩展控件（组合框/复选框/滚动条）+ 声明式 UI 工具 | ✅ 已落地（审计+审查修复完成） |
| UI7-MVP | 基础控件补齐（三态 checkbox / checkable push button / text-only tool button / radio button + button group / check-state 语义载荷 / DSL 与 O4 双跑扩展，`docs/ui/18` rev.2） | 🟢 **DEPLOYED_OK**：`4756c81` 上 CI/Portable/Quality #49（run `48933111193` / `48933111058` / `48933111106`）13 个 check 全绿；本地 Win32 ctest 18/18；W-UI3–5 仍为 Wayland 平台层后续，不混入本阶段 |
| **RHI 渲染层** | GPU 后端抽象（`CtRenderDevice` + Null/Ref/D3D11/OpenGL）+ 合批 + 与 `CtPaintBackend` 的桥接 | ✅ **RHI1a/1b + RHI2/3/4/5/6/7 全部落地**（RHI4 OpenGL 3.3 core 离屏像素一致；RHI5 GL 窗口 present + 1-v 镜像；RHI6 多窗口 + 共享 VB；RHI7 sRGB 编码 framebuffer；ctest 18/18，`docs/ui/12/13/14/15` `DEPLOYED_OK`） |
| MT4 | work-stealing / `CtPromise<T>` | ✅ 已落地（rev.6 `DEPLOYED_OK`；generation + 有界轮询规避 winpthread CV 死锁；20 次 thread_tests + 5 次全量 ctest 稳定） |
| 事件系统加固 | flat-map 分发表（E1）| ✅ 已落地（`docs/event-system/08` rev.1 `DEPLOYED_OK`，55 用例）；对象池 / `CtOpaqueEvent` 无真实需求降级 |
| 事件系统热路径加固 | 批量注册发布（P2 #8，Rev 16）+ 按线程版本校验快照缓存（P2 #7，Rev 17） | ✅ 已落地（`9beeb34` / `dec091d`）：启动期 O(N^2) COW 降为 O(N)+1 次发布；读入口在两次发布之间为无锁 `m_publishVersion` acquire 读 + 引用计数增减（~135 ns/call → ~13 ns/call），发布变更时回退 `std::atomic_load`；新增 11 条回归单测，本地 ctest 21/21 全绿。真无锁仍待 C++20 `std::atomic<shared_ptr>` |
| 跨平台 | 非 Win32 headless 构建 + Qt 侧 dual-run（P1，`docs/portability/01`） | ✅ 已落地（Linux CI：ubuntu-22.04 + Qt6 offscreen；core-only job 不构建 GPU 目标，GPU 目标改由 P3 独立 job 覆盖；Windows 本地 18/18） |
| B 跨平台 GL | Linux EGL headless GL 后端（B0，`docs/portability/02`） | 🟢 **DEPLOYED_OK**：B1 Win32 平台抽象 + B2 Linux EGL surfaceless + B3 Linux CI no-skip 门禁 + B4 文档回写全部闭合；CI/Portable/Quality #28（run `47477886430` / `47477886373` / `47477886325`）全绿，`rhi_gl_tests` Linux 非 skip；headless 配置仍不注册 present，X11 窗口 present 见 A 阶段 |
| B-UI 原生平台层 | 非 Win32 UI 平台层（X11 窗口/输入/事件源，B-UI0–3，`docs/ui/16` rev.3） | 🟢 **DEPLOYED_OK**：X11 窗口/事件源/映射器 + X11/Qt 控件树双跑已实现；审计 REJECT 修复至 PASS、审查 PASS；`7f1e745` 上 CI/Portable/Quality #40（`47519948334` / `47519948213` / `47519948355`）全绿，`linux-ui-native` xvfb job 无 skip；本地 Win32 18/18 |
| A Linux GL present | Linux X11/EGL 窗口 present（A-D1–D6，`docs/ui/13` rev.6 §16–17、`docs/portability/02` rev.4 §8） | 🟢 **DEPLOYED_OK**：共享 X11 句柄 POD + EGL 窗口 surface + xvfb present job；审计/审查 PASS；`6625979` 上 CI/Portable/Quality #43（`47605569722` / `47605569701` / `47605569681`）全绿，`linux-gl-present` 两个 GL 目标注册且非 skip；本地 Win32 18/18 |
| W-UI Wayland 平台层 | Wayland 原生 UI 平台层（`docs/ui/17` rev.3.2） | 🟡 **DEPLOYED_OK_WITH_WAIVER（含 Linux 平台验证豁免，非 CI 全绿）**：W-UI1–W-UI5 全部完成：W-UI1 共享时间锚点 + X11 等价迁移 + registry/connection/mapper 骨架；W-UI2 窗口/surface/xdg/EGL handle、手写完整 v6 表、POD 校验与窗口契约；W-UI3 `CtWaylandEventSource` 事件源/输入语义（D5 时间过滤与回绕、D6 键盘与重复、D7 对称 axis 抑制、D8 轮询顺序、D9 生命周期、drop trace 与限定范围零分配），本地 `ui3_wayland_platform_tests` 21 用例全绿；W-UI4 控件树级 Wayland 双跑 `dual_run_ui_wayland` + `dual_ui_wayland_compare` + `linux-wayland-ui` job，日志与 `docs/ui/09 §4` 15 行 golden 一致，本地 ctest 21/21 全绿；代码审计/审查 PASS；`c9c01f4` / `b7b4e20` 上 CI/Portable/Quality #53（run `49071867247` / `49071867296` / `49071867237`、`49073577780` / `49073577783` / `49073577779`）13 个 check 全绿；`a7af215` → `6e2642a`（修 `wl_interface` 编译错误）→ `aa0cbec`（修 `xkbcommon` 链接）后 CI/Portable/Quality 共 14 个 check 全绿（run `49101457223` 等），`linux-wayland-ui` 由失败转成功；W-UI5 由 `1ac25d4` 落地（`nativeDisplay` 全链注入 + `makeFrameForWindow` + `linux-gl-wayland-present` CI job），审计/审查 PASS、本地 ctest 21/21 全绿，`ca82c65` 上 Quality #94（TSan 含 `ui_tests`）与 CI #94 全绿；**豁免**：按用户决定跳过 `linux-gl-wayland-present` 的 Linux 平台验证（GitHub-hosted runner 无 GBM-capable KMS `renderD*` 节点，需 `crisp-wayland-gbm` self-hosted runner，见 `ci/wayland-egl-setup.md`），该 job 仍 queued 未转绿，`--no-tests=error`/零分配断言/no-skip 门禁均未放宽 |
| 质量硬化 | ASan/UBSan + GCC/Clang × Debug/Release + 重复测试（P2，`docs/quality/01`） | ✅ 已落地（`8c7724c` 上 CI#11 / Portable#11 / Quality#11 全绿；本地 Release/Debug 18/18，`DEPLOYED_OK`） |
| GPU CI 覆盖 | Windows `gpu-d3d11` / `gpu-opengl` 独立 job + 跳过目标注解（P3，`docs/quality/02`） | ✅ 已落地（`be66fd9`：CI #19 / Portable #19 / Quality #19 全绿；`DEPLOYED_OK`） |
| 分配与长稳门禁 | Null/Ref 稳态零分配 + RHI7 sRGB 编码路径 + 256 次格式切换长稳（C1，`docs/quality/03`） | ✅ 已落地（`rhi_tests` 74/74、repeat until-fail:5 全绿；`5c47074` 上 CI/Portable/Quality #22 全绿，`DEPLOYED_OK`） |
| CI 抖动治理（C2） | `dual_run_qt` 同步 `QTimerEvent` + golden trace + Qt-enabled repeat 门禁（`docs/event-system/05` rev.6） | ✅ 已落地（消除 `QBasicTimer`/`processEvents` 墙钟依赖；审计 REJECT→PASS、审查 PASS；Win32 18/18 + dual 20x 稳定；`linux-gl` / Quality repeat 门禁 `until-fail:3/5` + `--no-tests=error`，`DEPLOYED_OK`） |
| RHI7 | sRGB framebuffer（`docs/ui/15` rev.2：`kRgba8UnormSrgb=2` + 确定性 CPU 编码 + 四端 format 钩子 + G1-sRGB） | ✅ 已落地（审计/审查全闭合；`rhi_tests` 74 / `rhi_d3d11_tests` 11 / `rhi_gl_tests` 27 / `rhi_gl_present_tests` 11；ctest 18/18，`DEPLOYED_OK`） |
| RHI 后续 | MSAA / D3D12 / Vulkan 仍延后 | ⬜ 可选 |
| RHI6 | 一设备多窗口 present + 共享顶点缓冲（`docs/ui/14` rev.1） | ✅ 已落地（多目标 API + 共享 VB + 诊断钩子；审计/审查 PASS；3 次全量 ctest 18/18，`DEPLOYED_OK`） |

### 8.1 已知未动项（不阻塞，按版本政策归后续）

| 项 | 状态与归属 |
|----|-----------|
| 单线程分发优化 | ✅ 已落地：P2 #9（`67ab9d4`）新增 `detail::CtDispatchView`，每事件从单一 COW 快照一次解析 handlers/filters/observers 条目向量，`CtFlatTable::find()` 由最多 6 次降为 3 次；新增 3 条回归单测 |
| 主工具链切 C++20 / MSVC | 🟡 **MSVC 2022 C++20 全量编译通过（11/14 ctest），主工具链仍为 MinGW 8.1 / C++17**：已修复 CMake 守卫（`/utf-8`、`NOMINMAX`、`-Wall -Wextra`）、`CtTraceRecord` friend、`->template` 与 Windows `small` 局部名冲突；剩余 3 个 MSVC Debug x86 运行时差异（Wayland 句柄栈地址对齐、调试 CRT 分配计数、Win32 GL 伪句柄校验）未闭合，故不切换主工具链，详见 `docs/releases/v1.0.md` Known limitations |
| `ui` / `rhi` 导出为 installable CMake package | ✅ 已落地：四个子系统全部导出为 `CRISP` 组件包（`crisp::ui` / `crisp::rhi`）及独立 `crisp-ui` / `crisp-rhi` 包；`CRISPBuildOptions.cmake` 记录平台选项、`CRISPConfig.cmake` 通过 `find_dependency` 解析 X11/Wayland/Qt 依赖；下游安装消费 4 组件与独立包均编译运行通过（见 README §3.6） |
| vs Qt microbench + 基准回归门禁 | ✅ 已落地（`docs/quality/04`）：确定性计数门禁 `tests/event/test_perf_gate.cpp`（零分配 / 零 payload 拷贝移动 / 精确回调与 trace 计数 / 不重发布 COW 快照）+ 可选本地 `bench_event_vs_qt`（`-DCRISP_BUILD_BENCHMARKS=ON`，默认 OFF，不注册 CTest、不做耗时断言，仅以调用次数判定）；`event_tests` 72/72、本地 ctest 21/21 全绿 |

---

## 9. 关联文档

- 事件系统：`docs/event-system/`（README 索引）
- 多线程：`docs/threading/`（README 索引）
- UI 控件 / RHI：`docs/ui/`（README 索引，含 11/12/13 RHI 规范）
- 编码规范：`AGENTS.md`（强制）
