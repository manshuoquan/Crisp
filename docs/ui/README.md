# CRISP UI 控件子系统（crisp::ui）设计文档

> 目标：用现代 C++（C++17）逐步替代 Qt 的 GUI/Widgets 模块（`QWidget`/`QPainter`/`QStyle`/`QLayout`），作为事件系统（M1-M4）与多线程子系统（MT1-MT3）之后的第三个子系统，对应原路线图（`docs/event-system/03-rewrite-proposal.md` §5）的"阶段 3：替换 UI 层"。

## 文档系列

| 编号 | 文档 | 内容 |
|------|------|------|
| 01 | [01-qt-gui-architecture.md](./01-qt-gui-architecture.md) | Qt 6 GUI/Widgets 架构调研（QPA、QWidget 基座、QPainter、QStyle、布局、平台输入全链路） |
| 02 | [02-qt-gui-pain-points.md](./02-qt-gui-pain-points.md) | Qt GUI/Widgets 痛点分级分析（🔴/🟠/🟡 三级，9 类 30 项） |
| 03 | [03-rewrite-proposal.md](./03-rewrite-proposal.md) | crisp::ui 重写方案（六原则映射、分层架构、接口草案、里程碑路线） |
| 04 | [04-ui1-architecture.md](./04-ui1-architecture.md) | UI1 架构规范：对象树 + 显式状态 + 输入门禁 + 脏区 + 轨迹 |
| 05 | [05-ui2-architecture.md](./05-ui2-architecture.md) | UI2 架构规范：绘制基元 + PixelBuffer/GDI 后端 + 脏区合批 |
| 06 | [06-ui3-architecture.md](./06-ui3-architecture.md) | UI3 架构规范：平台窗口双模式 + 输入映射器 + 双跑对比 |
| 07 | [07-ui4-architecture.md](./07-ui4-architecture.md) | UI4 架构规范：基础控件集 + 布局 + 焦点链 |
| 08 | [08-ui5-architecture.md](./08-ui5-architecture.md) | UI5 架构规范：样式系统 + 绘制委托 |
| 09 | [09-ui3-o4-dual-run.md](./09-ui3-o4-dual-run.md) | UI3 O4 收尾：控件树级完整双跑（本文档，新建） |
| 10 | [10-ui6-architecture.md](./10-ui6-architecture.md) | UI6 架构规范：扩展控件（复选框/滚动条/组合框）+ 声明式 UI 生成器 |

## 里程碑

| 里程碑 | 内容 | 状态 |
|--------|------|------|
| UI0 | 调研文档（01/02）+ 重写方案（03） | ✅ |
| UI1 | 核心基座：`CtWidgetBase` 对象树 + 输入载荷下放核心层（CRISP 原生枚举） | ✅ 已落地 |
| UI2 | 绘制基元：`CtPainter` + `CtPaintBackend`（GDI + PixelBuffer）+ 脏区合成 | ✅ 已落地 |
| UI3 | 平台窗口双模式：Win32 原生 + Qt 宿主（复用 M3/M4 桥） | ✅ 已落地 |
| UI4 | 基础控件集 + 布局 + 焦点链：`CtLabel`/`CtPushButton`/`CtLineEdit` + `CtBoxLayout` + `CtFocusChain` | ✅ 已落地（07 架构规范） |
| UI5 | 样式系统：`CtStyle` 纯接口 + `CtBasicStyle` 三原色集 + 控件绘制委托 | ✅ 已落地（08 架构规范） |
| O4 | 控件树级完整双跑（Win32 vs Qt 宿主字节一致，09 收尾） | ✅ 已落地 |
| UI6 | 扩展控件 + 声明式 UI 工具（10 架构规范） | ✅ 已落地（编码+测试全绿，待审计/审查收尾） |

## 关键咬合点

- **复用（事件系统）**：`CtEvent<T>` 类型化事件、`CtDispatcher` 分发、`CtReceiver` 控件事件载体、`CtEventLoop`/`CtQueue`/`CtEventSource`（平台消息泵与定时器）、`CtTrace`（控件生命周期/绘制可观测）、`CtThreadAffinity`（UI 线程规则）。
- **复用（多线程）**：`CtFuture` + 线程→事件回传桥（控件重活丢后台，完成回投 UI 线程）。
- **前置改造（UI pre-M1，commit c3f0b2f）✅ 已落地**：核心层 `crisp::input` 原生载荷已落地（`src/event/ct_input.h`/`ct_mouse_payload.h`/`ct_key_payload.h`，原生枚举 `CtMouseButton`/`CtKeyButton`/`CtModifiers`/`CtMouseAction`/`CtKeyAction`，`text` 为 `std::u16string`），对应事件系统 06 §8 开放问题 #1/#2 已解决。桥层保留 Qt 字段版本（`src/bridge/qt_mouse_payload.h`/`qt_key_payload.h`）作 M3/M4 兼容。UI1 起控件直接消费核心层载荷，不再涉及载荷类型改造（迁移路径见 [03 §4.1.3](./03-rewrite-proposal.md)）。
- **平台层例外条款**：核心层 `crisp::ui` 纯 C++17 零 Qt/Win32 依赖；平台层 `CtPlatformWindow` 可依赖 Win32/GDI 或 Qt（仿 M3 桥契约写法，见 [03 §2.3](./03-rewrite-proposal.md)）。

## 关联文档

- 事件系统（前置）：[docs/event-system/](../event-system/README.md)
- 多线程子系统（并行前置）：[docs/threading/](../threading/README.md)
- Qt 6 UI/事件调研总纲：[docs/qt6-xml-ui-and-event-system.md](../qt6-xml-ui-and-event-system.md)
- 项目编码规范：`AGENTS.md`（强制）
