# CRISP UI 原生平台层：非 Win32 主线上第一步（X11）

> 版本：**rev.3**（rev.0 REJECT → rev.1 REJECT → rev.2 实现完成；rev.3 写入 B-UI3 验收回写，见 §10）
> 状态：`ARCH_REVIEW_PASS` + B-UI1/B-UI2/B-UI3 全部完成，**`DEPLOYED_OK`**；
> 代码审计 REJECT 打回后全部 MUST/WARN 修复并复审 PASS，代码审查 PASS；
> `linux-ui-native` job 已在 `7f1e745` 上实机编译并经 xvfb 运行全绿，证据见 §10。
> 权威前置：`AGENTS.md` 六原则；`docs/ui/06-ui3-architecture.md` §4.1–§4.3 / D1–D12；
> `docs/ui/09-ui3-o4-dual-run.md` §6；`docs/portability/01-non-win32-host-architecture.md` D7；
> `docs/portability/02-linux-gl-backend.md` D1 的不透明句柄/平台单 TU 模式。
> 基线：Win32 原生 + Qt 宿主双模式已 `DEPLOYED_OK`；Linux 目前仅有 Qt offscreen
> 双跑与 EGL headless GL，没有原生窗口/输入层。

---

## 0. 本阶段定位

本项目以现代 C++ 构建自研框架，Qt 作为设计参照与 dual-run 基线；对外不宣称替代目标。
P1 只验证了非 Win32 上核心测试与 Qt 侧 dual-run 可运行，并明确规定
**P1 不写 POSIX 替身**（`docs/portability/01` D7）。
本阶段（下称 B-UI）正式开启非 Win32 原生平台主线，第一步选择 **X11 / Xlib**：

- X11 是 Ubuntu 22.04 CI 可直接提供 `xvfb-run` 的最小窗口/输入宿主；
- 它与已落地的 EGL `GLX/X11` 路径兼容，后续可接 `CtRhiPaintBackend`；
- Wayland 需要额外的 compositor/协议栈，第一阶段明确延后（§1.2）。

本阶段只建立**窗口 + 输入 + 事件循环接入 + 双跑验证**，不承诺 X11 窗口的原生
present/paint；绘制仍走已有的 `CtPaintBackendPixelBuffer` 或 RHI 离屏后端。

---

## 1. 目标与非目标

### 1.1 目标（G1–G5）

| 编号 | 目标 | 判据 |
|------|------|------|
| G1 | 公共 UI 层不感知 X11 | `src/ui/*.h/.cpp` 零 `<X11/*>`；X11 类型只在 `src/ui/platform/x11/` |
| G2 | 复用同一 `CtPlatformWindow` 接口 | `CtPlatformWindowX11` 实现 `surfaceSize/show/hide/eventSource`，无新增接口 |
| G3 | 复用同一映射边界 | X11 键码经 `CtKeySourceKind::kX11KeySym` 进入 `mapKeyToCt()` 共享语义表，不新建第三套语义表 |
| G4 | 原生事件源接入 `CtEventLoop` | `CtX11EventSource<CtUiEventSet>` 强类型 push，`needsPollingWakeup()==true`，16ms 超时唤醒 |
| G5 | 与 Qt 宿主控件树级双跑一致 | Linux 上 `dual_run_ui_x11` 与 `dual_run_ui_qt` 日志逐字节一致；timestamp/text 仍排除 |

### 1.2 非目标

| 项 | 理由 |
|----|------|
| Wayland | 协议栈/compositor 超出第一阶段；保留为后续独立平台实现 |
| X11 原生 paint/present | 与 RHI X11 surface 是另一阶段；本阶段只做输入/窗口契约 |
| 非 ASCII 文本输入 | 现有 D12 已排除 text 字节；X11 只映射按键语义，文本留空 |
| 多窗口 / 多屏 / DPI | UI3 首版单窗口/单 UI 线程、无全局坐标（docs/ui/06 §1.2） |
| 修改 Qt 桥行为 | 双跑基线必须冻结；Qt 侧改动需单独评审 |

---

## 2. 设计原则与硬约束

1. **类型安全第一**：事件集仍为 `CtUiEventSet`；`poll()` 先断言
   `queue.eventSetId() == CtTypeKey<EventSet>::value()`，再 `static_cast` 强类型 push（MUST-2）。
2. **所有权明确**：`CtPlatformWindowX11` 独占 `Display*` 与 `Window`；事件源只借用它们。
   析构先 `deactivate() + detachSource()`，再销毁窗口/关闭 Display（D11/MUST-6）。
3. **平台边界显式**：公共头只有 `void*`/`std::uintptr_t` 不透明句柄；Xlib 头只允许在
   `platform/x11/*.cpp` 出现。
4. **零堆分配热路径**：`poll()` 在栈上构造 `CtX11Msg`，映射结果用
   `CtInputMapperResult` variant 值语义，不 new/alloc。
5. **无代码生成**：不使用 moc/qmake；X11 平台 TU 由 CMake 条件加入。
6. **双跑语义不变**：X11 与 Qt 宿主使用同一 `CtUiDualModel`、同一语义输入序列；
   timestamp 与 text 字节不进入比较日志（D6/D12/WARN-2）。

---

## 3. 架构决策

### D1：平台目录与不透明边界

新增 `src/ui/platform/x11/`：

```
ct_x11_types.h/.cpp       CtX11Msg（纯值语义，不含 Xlib 类型）
ct_x11_mapper.h/.cpp      mapX11Mouse / mapX11Key；Xlib KeySym 常量只在此 TU
ct_x11_event_source.h/.inl/.cpp   CtX11EventSource<EventSet>，.cpp 含 Xlib 与显式实例化
ct_platform_window_x11.h/.cpp     CtPlatformWindowX11，.cpp 含 Xlib
```

- 公共核心头**唯一**改动是 `CtKeySourceKind::kX11KeySym = 2`；核心映射表只放归一化后的
  `std::uint32_t` 数值常量，不含 Xlib 头（MUST-7）。
- `CtX11Msg` 字段：`type/time/x/y/state/keySym`。`time` 是 X server 自上次 reset 起的
  32 位毫秒，**不等同于** `GetTickCount64()` 的系统启动纪元；时间戳通过 D6 的 server-time
  锚点偏移换算，不直接当作 boot 毫秒使用。

### D2：窗口生命周期

`CtPlatformWindowX11` 持有 `Display*` + `Window`，构造时：

1. `XOpenDisplay(nullptr)`；
2. `XCreateSimpleWindow`；
3. `XSelectInput` 选择 `KeyPress|KeyRelease|ButtonPress|ButtonRelease|PointerMotion|StructureNotify|Exposure`；
4. `XInternAtom("WM_DELETE_WINDOW")` + `XSetWMProtocols`；
5. 创建并持有 `CtX11EventSource<CtUiEventSet>`。

析构逆序严格复述 D11：在窗口 dtor 内先 `eventSource()->deactivate()`，再取
`CtEventLoop::current()` 并调用 `detachSource(source)`（传入 `std::shared_ptr<CtEventSource>`
**值**，匹配 `CtEventLoop::detachSource(const std::shared_ptr<CtEventSource>&)` 实际签名），
然后 `XDestroyWindow` → `XCloseDisplay`。`poll()` 首行检查 `m_active` 与 borrowed 句柄，
未激活/已释放时直接返回。
窗口类不调用 `XInitThreads()`；单 UI 线程亲和（UI3 §1.2）。

### D3：事件源与轮询

`CtX11EventSource<EventSet>::poll()`：

1. **守卫**：`if (!m_active || m_display == nullptr || m_window == 0) return;`（D11 UAF 防护）；
2. `x11NextMessage(display, window, CtX11Msg*)` 用 `XPending` + `XNextEvent` 非阻塞排空队列；
3. `mapX11Mouse` / `mapX11Key` 生成 `CtInputMapperResult`；
4. `std::visit` 后按 `std::decay_t` 强类型调用
   `CtQueue<EventSet>::push<T>(std::weak_ptr<CtReceiver>{}, CtEvent<T>(kSystem, payload))`
   ——空 `weak_ptr` 为广播，签名与 Win32 源逐字一致（Win32 `ct_win32_event_source.cpp:100-101`）；
5. `keySym` 无法映射时走 `kUnknown` 并调用 `recordAsyncDrop()`（D8/MUST-5）；
6. `Expose` / `ConfigureNotify` 只更新窗口尺寸；`WM_DELETE_WINDOW` 的 `ClientMessage`
   置位 `m_closeRequested`，通过 X11-only 的 `closeRequested()` 访问器上报，不注入 UI EventSet。

`needsPollingWakeup()` 返回 `true`：X11 fd 不接入 `CtQueue` 条件变量，复用 D10 的 16ms 超时等待。
`poll()` 不调用 `XFlush` 以外的阻塞 API；不使用全局事件循环。

### D4：键位与修饰键

- `CtKeySourceKind` 新增 `kX11KeySym = 2`；`mapKeyToCt()` 共享表以**归一化后的 uint32 数值**
  新增 Tab/Enter/Escape/F1–F12/方向键/Home/End/PageUp/PageDown/Backspace/Delete/Insert/Space/CapsLock 行。
- X11 mapper 用 `XLookupKeysym(&xkey, 0)` 取**未移位 KeySym**：字母 `a–z` 归一化到 `A–Z`，
  其它 ASCII（`0x20–0x7E`）原样；非 ASCII/布局扩展键一律 `kUnknown`。这样同一物理键在
  Win32 `VK_A` / Qt `Key_A` / X11 `XK_a` 都映射到 `CtKeyButton::kA`（D3 跨模式一致）。
- 修饰键从 `XEvent.xkey.state/xbutton.state` 读取，使用 `ControlMask/ShiftMask/Mod1Mask/Mod4Mask`；
  与 Win32 `MK_*` / Qt `keyboardModifiers()` 保持语义一致。
- 自动重复：事件源维护当前按下的 KeySym 集合；同键第二次 `KeyPress` 且无 `KeyRelease`
  时置 `CtKeyPayload::isAutoRepeat = true`，`KeyRelease` 清除。
- 双击复用 `isDoubleClick(CtDblClickState&, ...)`；X11 固定 `kX11DoubleClickGap = 500ms`、
  `kX11DoubleClickDistance = 4px` 并在单测锁定。**X11/Qt 控件树双跑序列不含双击**
  （`dual_run_ui_x11` 只发单击），因此不影响 G5 的逐字节一致。

### D5：定时器

X11 没有 WM_TIMER 等价事件。原生路径使用 M2 已有的 `CtTimerEventSource<CtUiEventSet>`，
由应用显式 attach 到 `CtEventLoop`；`CtX11EventSource` 不处理定时器。
D5 的 Win32 表述保留为“Win32 专属 WM_TIMER 映射”，新文档不改写历史决策。

### D6：时间戳与 text

- `CtX11Msg::time` 是 X server 自上次 reset 起的 32 位毫秒，**不是**系统启动毫秒。
  事件源 `activate()` 时对自身窗口做一次
  `XChangeProperty(display, window, CRISP_X11_SERVER_TIME, XA_ATOM, 32,
  PropModeReplace, nullptr, 0)`（窗口已先 `XSelectInput(...|PropertyChangeMask)`），
  再从队列读回该 `PropertyNotify` 的 `xproperty.time` 作为 `serverNowMs`，
  同时记录 `anchorSteady = steady_clock::now()`；偏移
  `offset = anchorSteady - milliseconds(serverNowMs)`。事件时间戳 =
  `offset + milliseconds(eventTime + epoch * 2^32)`，`epoch` 仅在检测到 server time
  低 32 位真实回绕（`eventTime < lastServerTime && (lastServerTime - eventTime) > 2^31`）
  时递增；旧公式 `eventTime + 2^31 < lastServerTime` 会对上半区递增时间误判，已废弃。
  X11 PropertyNotify
  时间戳由 server 写入，比 `ClientMessage` 更可靠，也不依赖客户端伪造时间字段。
  激活期若读到其它事件，缓存到源内小队列（固定容量，不分配）并在首次 `poll()` 回放。
- `input_mapper_timestamp_filled` 用例通过 X11-only test hook
  `setTimeAnchorForTest(anchorSteady, serverNowMs)` 注入锚点（无需真实 server 时间往返），
  给定 `eventTime = serverNow + 5` 后断言换算出的 `CtMousePayload::timestamp` 与
  `steady_clock::now()` 偏差有界；不比较绝对纪元。
- X11 mapper 的 `CtKeyPayload::text` 留空（与 Win32 D12 一致）；Qt 宿主保留 text，
  双跑日志只比较 `E <len>`，不比较字节。
- 双跑日志格式沿用 `C x y` / `E <len>` / `F <objectId>`，三条排除契约不变。

### D7：绘制边界

本阶段 `CtPlatformWindowX11::surfaceSize()` 供 backing store 使用；窗口不提供
`nativeHandle()` 给 paint 后端。Paint 仍为 `CtPaintBackendPixelBuffer`（双跑）或
RHI 离屏后端。原生 X11 present 需另立规范，避免把 GL/EGL 决策混入 UI3 输入契约。

### D8：CMake 门控

- 新增 `option(CRISP_UI_X11 "Build the X11 native UI platform layer" ON)`。
- `UNIX AND NOT APPLE` 且开启时 `find_package(X11 REQUIRED)`，加入 `src/ui/platform/x11/*.cpp/.inl`
  并链 `X11::X11`；其它平台分支不变。
- **必须显式关闭的现有 job（逐项）**：
  - `ci.yml`：`build`、`gpu-d3d11`、`gpu-opengl`（Windows 本不构建 X11，但显式 OFF 固化意图）；
  - `portable.yml`：`linux-headless`、`linux-gl`（后者无 Xvfb，不能注册窗口测试）；
  - `quality.yml`：`sanitizers`、`matrix` 的 4 个配置、`repeat`。
- 新增 `portable.yml` 的 `linux-ui-native` job：显式 `bash -eo pipefail {0}`、安装
  `libgl1-mesa-dev libx11-dev xvfb xauth qt6-base-dev`、配置 `-DCRISP_UI_X11=ON`；
  `libgl1-mesa-dev` 是 Qt6Gui CMake 配置在 Ubuntu 上的必需依赖，缺失会导致
  `dual_ui_x11_compare` 不注册。测试用
  `xvfb-run -a` 启动。
- 工厂/目标不引入第三个 UI 开关名；选项名全项目唯一为 `CRISP_UI_X11`。

### D9：测试与 CI 门禁

- `ui3_x11_platform_tests`：复用 `tests/ui/platform/main.cpp` 框架，覆盖
  ①X11 mapper 表驱动（含大小写 KeySym 归一）；②`input_mapper_timestamp_filled`（注入锚点，
  偏差有界）；③auto-repeat 置位/释放清除；④未知键 `recordAsyncDrop` trace；
  ⑤窗口契约（`surfaceSize/show/hide/closeRequested`）；⑥`poll()` 未激活守卫；
  ⑦零堆分配：新增 `tests/ui/platform/alloc_counter.h/.cpp`（导出
  `g_allocCount` / `g_counting` 与全局 `operator new/delete`），只由
  `ui3_x11_platform_tests` 链接；`activate()` 的事件缓存为固定容量数组，不分配。
- `dual_run_ui_x11`：新后端用 `mapX11*` 产出 core payload，驱动同一
  `CtUiDualModel`；`dual_run_ui_qt` 不变；新增 `dual_ui_x11_compare` 逐字节比对，
  使用 `DEPENDS` 保证顺序并拒绝空日志。若配置时 Qt6 不可用，比较器退回
  golden trace（与 Win32/Qt 双跑日志同形），避免 native 路径静默漏检。
  X11 序列只含单击，不含双击与 text 字节比较。
- `linux-ui-native` job：
  1. 配置后 grep `ui3_x11_platform_tests` 与 `dual_run_ui_x11` / `dual_ui_x11_compare`
     在 `CTestTestfile.cmake` 注册（注册门禁只验“出现”，不验通过）；
  2. 用 `xvfb-run -a bash ci/ci_step.sh Test ctest --test-dir build --output-on-failure`
     运行全量 ctest；
  3. 在 `Test.log` 上 grep 目标名出现且不含 `***Skipped`；
  4. `--no-tests=error` 用于任何 `-R` 过滤步骤，杜绝零测试假绿。
- Wayland 不在本阶段注册任何测试。

### D10：文档同步

- 本文件升 rev.3 并在 §10 写实现回写，最终状态为 `DEPLOYED_OK`。
- `docs/ui/06` 追加“原生非 Win32 平台实现”交叉引用，不改写 D1–D12 历史决策。
- `docs/ui/09` 追加“X11 vs Qt 控件树双跑”用例说明。
- `docs/portability/01` D7 保持 P1 历史不变量，追加“B-UI 阶段已扩展 X11 原生层”的交叉引用。
- `docs/status.md` / `README.md` 同步状态。

---

## 4. 公共接口增量（最小集）

```cpp
// src/ui/ct_input_mapper.h (only change in the public core header)
enum class CtKeySourceKind : std::uint8_t {
    kWin32Vk = 0,
    kQtKey = 1,
    kX11KeySym = 2,   // X11 KeySym value (B-UI D4)
};
```

除此之外 `CtPlatformWindow` / `CtUiEventSet` / `CtInputMapperResult` / `CtRawMsg`
的既有签名均不变。`CtX11Msg` 与 `mapX11*` 声明只放在 `platform/x11/`，不污染公共头。

---

## 5. 验收清单

| # | 判据 |
|---|------|
| V1 | `grep -rn "X11/" src/ui --include='*.h' --include='*.cpp' --exclude-dir=x11` 为空 |
| V2 | `ui3_x11_platform_tests` 在 Linux native job 注册且非 skip |
| V3 | `dual_run_ui_x11` 与 `dual_run_ui_qt` 日志逐字节一致，空日志 FATAL |
| V4 | `rhi_gl_tests` / 原 core-only job 行为不变；新选项不影响 Win32 |
| V5 | 代码审计无 `[MUST]`；架构审查 PASS；远端 `linux-ui-native` 全绿 |
| V6 | 无 Qt / moc / qmake 出现在 `src/ui/platform/x11/` 的原生路径 |

---

## 6. 里程碑

| 阶段 | 内容 | 产出 |
|------|------|------|
| B-UI0 | 本架构规范审查至 PASS | 本文件 rev.1 |
| B-UI1 | X11 窗口/事件源/mapper 实现 | `src/ui/platform/x11/` + CMake |
| B-UI2 | X11 平台单测 + X11/Qt 控件树双跑 | 新测试目标与 CI job |
| B-UI3 | 远端 CI 验证与文档回写 | `DEPLOYED_OK` |

---

## 7. rev.0 架构审查问题闭合（rev.1）

| 档 / 编号 | rev.0 问题 | rev.1 修订 |
|---|---|---|
| P1-1 | 把 X11 `Time` 误当 `GetTickCount64()` 纪元；无锚点机制、无 timestamp 用例 | D1 删除错误表述；rev.1 D6 的 self-ClientMessage 锚点不可靠，rev.2 D6 改为 server 生成的 `PropertyNotify` 锚点 + `offset/epoch` 换算与 32 位回绕；D9 增加 `input_mapper_timestamp_filled` 有界断言 |
| P1-2 | CI 无 `xvfb-run`，窗口契约测试无法真跑 | D8/D9 明确 `linux-ui-native` job 安装 xvfb，测试用 `xvfb-run -a`，并区分合成 mapper 用例与真实窗口用例 |
| P2-1 | 大小写 KeySym 归一与双击窗口不一致 | D4 用 `XLookupKeysym(...,0)` + `a–z → A–Z` 归一；双击固定并在 X11/Qt 控件树双跑中禁用双击 |
| P2-2 | D11 销毁序含糊、poll 无守卫 | D2 逐字复述 dtor 内 `deactivate` + `CtEventLoop::current()->detachSource(source)`（shared_ptr 值参）；D3 poll 首行守卫 borrowed 句柄 |
| P2-3 | 默认 ON 下 CI job 清单不完整、`linux-gl` 会误注册窗口测试 | D8 逐项列出 `ci.yml` 3 个 job、`portable.yml` 2 个 job、`quality.yml` sanitizers/matrix×4/repeat 必须 OFF |
| P2-4 | `push<T>` 签名缺失、auto-repeat 未定义 | D3 写死 `push<T>(std::weak_ptr<CtReceiver>{}, CtEvent<T>(kSystem, payload))`；D4 定义 press/release 跟踪与 `isAutoRepeat` |
| P3-1 | “Xlib 常量只在此 TU”与核心表新增 X11 常量冲突 | D1 澄清核心表只放归一化 `uint32_t` 数值，无 Xlib 头 |
| P3-2 | `WM_DELETE_WINDOW` 无消费者 | D3 增加 X11-only `closeRequested()` 访问器，窗口转发；不注入 UI EventSet |
| P3-3 | 公共头最小集表述冲突 | D1/§4 统一为仅 `CtKeySourceKind::kX11KeySym = 2` 一处公共头改动 |
| P3-4 | 零分配断言落点不明 | rev.1 指向不存在的 `alloc_tracking.h`；rev.2 D9 改为新增 `tests/ui/platform/alloc_counter.h/.cpp`，只由 X11 平台测试链接 |

---

## 8. rev.1 架构审查问题闭合（rev.2）

| 档 / 编号 | rev.1 问题 | rev.2 修订 |
|---|---|---|
| P1-1 | 自投递 `ClientMessage` 的 `time` 由客户端填写，不能证明 server 时刻；锚点仍可被伪造 | D6 改为 `XChangeProperty` 触发 server 写入的 `PropertyNotify.time`，窗口选择 `PropertyChangeMask`；激活期其它事件进固定容量缓存 |
| P2-1 | `detachSource()` 签名写错，文档与 `CtEventLoop` 实际 shared_ptr API 冲突 | D2 改为 `detachSource(source)`（值传 `std::shared_ptr<CtEventSource>`），并明确由窗口 dtor 调用 |
| P3-1 | 零分配 hook 指向不存在的 `tests/ui/alloc_tracking.h` | D9 明确新增 `tests/ui/platform/alloc_counter.h/.cpp`，并限定仅 `ui3_x11_platform_tests` 链接，避免与 `ui3_qt_mapper_tests` 的内联 anchor 冲突 |

---

## 10. B-UI3 验收回写（rev.3）

| 项 | 结果 |
|---|---|
| 实现范围 | B-UI0 架构审查 PASS；B-UI1 X11 窗口/事件源/mapper 落地；B-UI2 单测 + X11/Qt 控件树双跑落地；B-UI3 远端验收完成 |
| 质量门禁 | 代码审计多次 REJECT 后全部 MUST/WARN 修复并复审 PASS；代码审查 PASS；本地 Win32 18/18；`thread_tests` 本地 50 次重复通过 |
| Linux 实机 | `linux-ui-native` job 在 xvfb 下编译并运行全量 CTest；`ui3_x11_platform_tests`、`dual_run_ui_x11`、`dual_ui_x11_compare` 均注册且未 `***Skipped` |
| 关键修复 | Qt6Gui 依赖 `libgl1-mesa-dev`；比较器在配置期按 `Qt6_FOUND` 选择 Qt 日志或 golden trace；Xlib 头/`Atom`/`XClientMessageEvent` 编译修正；X11 时间戳按毫秒换算并补齐 2^31 严格回绕边界；CI annotation 输出断言行；work-stealing 优先级用例先等待 gate 进入 `kRunning` 再提交被测任务 |
| 远端证据 | `7f1e745` 上 CI #40（`47519948334`）、Portable #40（`47519948213`）、Quality #40（`47519948355`）全绿，无错误 annotation |

结论：B-UI 主线（非 Win32 原生 UI 平台层）满足 D10 文档同步与全部验收清单，状态回写为 `DEPLOYED_OK`。

---

ARCH_REVIEW_PASS_READY_FOR_IMPLEMENTATION
IMPLEMENTED_READY_FOR_CI
DEPLOYED_OK
