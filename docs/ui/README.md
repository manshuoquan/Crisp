# CRISP UI 控件子系统（crisp::ui）设计文档

> 目标：用现代 C++（C++17）实现自研 GUI/Widgets 子系统（`QWidget`/`QPainter`/`QStyle`/`QLayout` 的对标设计），作为事件系统（M1-M4）与多线程子系统（MT1-MT3）之后的第三个子系统，对应原路线图（`docs/event-system/03-rewrite-proposal.md` §5）的"阶段 3：UI 层"。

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
| 10 | [10-ui6-architecture.md](./10-ui6-architecture.md) | UI6 架构规范：扩展控件（复选框/滚动条/组合框）+ 离线声明式 UI 工具（无构建期代码生成） |
| 11 | [11-rhi-architecture.md](./11-rhi-architecture.md) | RHI 架构规范：设备抽象 + Null/Ref/D3D11 后端 + 合批/atlas/trace（rev.9，RHI7 回写） |
| 12 | [12-rhi4-opengl-architecture.md](./12-rhi4-opengl-architecture.md) | RHI4 架构规范：OpenGL 3.3 core 离屏后端（自研 loader + 像素一致），rev.10（B 阶段平台抽象/EGL 回写，`DEPLOYED_OK`） |
| 13 | [13-rhi5-window-presentation.md](./13-rhi5-window-presentation.md) | RHI5 架构规范：OpenGL 窗口 present（drawable 切换 + 1-v 镜像 + 真实窗口像素校验），rev.6（Linux X11/EGL 窗口 present 回写，`DEPLOYED_OK`） |
| 14 | [14-rhi6-multi-window-and-shared-vb.md](./14-rhi6-multi-window-and-shared-vb.md) | RHI6 架构规范：一设备多窗口 present + 共享 streaming vertex buffer（additive API），rev.1 `DEPLOYED_OK` |
| 15 | [15-rhi7-srgb-framebuffer.md](./15-rhi7-srgb-framebuffer.md) | RHI7 架构规范：additive sRGB 编码 framebuffer（确定性 CPU 编码 + G1-sRGB），rev.2 `DEPLOYED_OK` |
| 16 | [16-native-ui-platform-layer.md](./16-native-ui-platform-layer.md) | 非 Win32 原生 UI 平台层（X11 窗口/输入/事件源 + X11/Qt 控件树双跑），rev.3；B-UI1/2/3 全部完成，`DEPLOYED_OK` |
| 17 | [17-wayland-native-ui-platform-layer.md](./17-wayland-native-ui-platform-layer.md) | Wayland 原生 UI 平台层（namespace/目录/CMake 门控 + xkbcommon 输入映射 + 共享时间锚点 + xdg-shell 手写接口 + EGL wayland present + Linux/Wayland CI），rev.3.3（W-UI1–5 全部编码：时间锚点/X11 等价迁移/registry-connection-mapper/kWaylandKeySym、窗口/surface/xdg/EGL handle、事件源与输入语义、控件树级 Wayland 双跑 + `linux-wayland-ui` CI job、W-UI5 EGL wayland present 显式 `nativeDisplay` 全链注入 + `makeFrameForWindow` + `linux-gl-wayland-present` CI job），`DEPLOYED_OK`（审计/审查 PASS；`linux-gl-wayland-present` Linux 平台验证按用户决定跳过，其余 CI 全绿，见 `ci/wayland-egl-setup.md`） |
| 18 | [18-ui7-basic-widgets-architecture.md](./18-ui7-basic-widgets-architecture.md) | UI7-MVP 基础控件补齐（三态 checkbox / checkable push button / text-only tool button / radio button + button group / 新 check-state 载荷 / DSL 扩展 / O4 双跑扩展），rev.2 `DEPLOYED_OK` |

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
| UI6 | 扩展控件 + 声明式 UI 工具（10 架构规范） | ✅ 已落地（审计+审查修复完成，测试全绿） |
| UI7-MVP | 基础控件补齐：三态 checkbox + checkable push/tool button + radio/group + DSL/O4 扩展（18 架构规范） | ✅ 已落地（`DEPLOYED_OK`，13/13 CI 全绿） |
| RHI1a/1b | 设备接口 + Null 捕获 + Ref 参考光栅 + 实心路径合批 + 字形 atlas | ✅ 已落地（11 架构规范 rev.9） |
| RHI2/RHI3 | D3D11 离屏像素一致 + 窗口交换链 present | ✅ 已落地 |
| RHI4a | OpenGL 3.3 core 离屏后端（loader/context/设备骨架/实心路径） | ✅ 已落地（审计+审查修复完成，ctest 17/17，GL vs Ref 像素一致） |
| RHI4b | 纹理路径 + R8 行距零拷贝 + 端到端 | ✅ 已落地（审计+审查修复完成，24/24 GL 用例，端到端 GL vs PixelBuffer/D3D11 一致，RHI4 `DEPLOYED_OK`） |
| RHI5 | GL 窗口 present（drawable 切换 + 1-v 镜像 + 真实窗口像素校验） | ✅ 已落地（13 架构规范 rev.5 三轮审查 PASS，ctest 18/18，`DEPLOYED_OK`） |
| RHI6 | 一设备多窗口 present + 共享顶点缓冲 | ✅ 已落地（14 架构规范 rev.1 `DEPLOYED_OK`：多目标 API + 共享 VB + 诊断钩子，ctest 18/18） |
| RHI7 | sRGB framebuffer（确定性 CPU 编码 + G1-sRGB） | ✅ 已落地（15 架构规范 rev.2 `DEPLOYED_OK`：四端 format 钩子 + 编码写入路径，旧 G1 UNORM 零修改，ctest 18/18） |
| B 跨平台 GL | Win32 WGL + Linux EGL surfaceless 平台抽象 | ✅ 已落地（`docs/portability/02` B1-B4，CI/Portable/Quality #28 全绿，`DEPLOYED_OK`） |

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
