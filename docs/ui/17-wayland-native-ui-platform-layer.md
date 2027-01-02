# CRISP UI 原生平台层：Wayland 原生 UI 平台层（A 方向）

> 版本：**rev.3.3**（rev.3.2 基础上闭合 W-UI5 Wayland GL 窗口 present 并回写 `DEPLOYED_OK`，含 Linux 平台验证豁免说明）
> 状态：**DEPLOYED_OK（含 Linux 平台验证豁免；W-UI5 已编码并审计/审查 PASS）**；W-UI1/W-UI2/W-UI3/W-UI4 审计/审查 PASS。W-UI3 事件源/输入语义已落地且本地 `ui3_wayland_platform_tests` 21 用例全绿（限定范围零分配断言通过）；`c9c01f4` / `b7b4e20` 上 CI/Portable/Quality #53（run `49071867247` / `49071867296` / `49071867237`、`49073577780` / `49073577783` / `49073577779`）13 个 check 全绿。W-UI4 控件树级 Wayland 双跑已落地：`dual_run_ui_wayland` + `dual_ui_wayland_compare` + `linux-wayland-ui` job，日志与 `docs/ui/09 §4` 15 行 golden 一致；本地 ctest 21/21 全绿。`a7af215`（实现）、`6e2642a`（修 `wl_interface` 编译错误）、`aa0cbec`（修 `xkbcommon` 链接）三次提交后，`aa0cbec` 上 CI/Portable/Quality 共 14 个 check 全绿（run `49101457223` 等），`linux-wayland-ui` 由失败转成功；两次失败均为 W-UI2/W-UI3 遗留缺陷（此前所有 job 均 `CRISP_UI_WAYLAND=OFF`，native 块从未编译，W-UI4 首次开启才暴露），已审计复核闭合。W-UI5 已由 `1ac25d4` 落地（`nativeDisplay` 全链注入 + `makeFrameForWindow` + `linux-gl-wayland-present` CI job），代码审计/审查 PASS、本地 Win32 ctest 21/21 全绿；`ca82c65` 上 Quality #94（ThreadSanitizer 含 `ui_tests`、ASan+UBSan、Repeat flaky 全绿）与 CI #94 全绿，`linux-wayland-ui` 绿。**豁免说明**：按用户决定跳过 `linux-gl-wayland-present` 的 Linux 平台验证（GitHub-hosted runner 无 GBM-capable KMS `renderD*` 节点，需 `crisp-wayland-gbm` self-hosted runner，见 `ci/wayland-egl-setup.md`），该 CI job 仍处于 queued、尚未转绿；`--no-tests=error`、零分配断言与 no-skip 门禁均未放宽，本次 `DEPLOYED_OK` 属带豁免的收尾。
>
> **UI8 W1-b 覆盖（docs/ui/20 rev.3 §5.2）**：下文 W-UI4 定稿时引用的 `docs/ui/09 §4` golden 为 15 行；UI8 W1-b 起权威 golden 为 19 行（追加 `V 12 50` / `V 12 3` / `V 13 75` / `T 11 2`，步骤 9-12 见 `docs/ui/09` §2）。历史正文与 15 行代码块保留不改。
> 权威前置：`AGENTS.md` 六原则（rev.3 将原则 6 明确为"无构建期代码生成"）；`docs/style-guide.md`；`docs/ui/16-native-ui-platform-layer.md` rev.3 D1–D10（`DEPLOYED_OK`，其中 **D9 为 golden trace fallback 机制权威**）；`docs/ui/13-rhi5-window-presentation.md` rev.6 §16–17（Linux X11/EGL 窗口 present，`DEPLOYED_OK`）；`docs/ui/06-ui3-architecture.md` §4.1；`docs/ui/09-ui3-o4-dual-run.md` **§2 固定语义序列 + §4 日志格式/golden**。
> 基线：Win32 原生 + Qt 宿主双模式、X11 原生 UI 平台层、Linux X11/EGL present 均已 `DEPLOYED_OK`。本提案**只新增** Wayland 平台实现，不改写上述历史决策。
> **公共头增量完整计数为 6 处，全部源码兼容、既有调用点零改动**：① `CtKeySourceKind::kWaylandKeySym = 3`；② `CtGlContext::create(CtGlApi&, CtRhiError&, void* nativeDisplay = nullptr)`；③ `CtRenderDeviceGl::create(const CtRenderDeviceDesc&, CtRhiError&, void* nativeDisplay = nullptr)`；④ `CtGlPlatform::createOffscreenContext(int, int, CtRhiError&, void* nativeDisplay = nullptr)`；⑤ `src/event/ct_input.h` 增 `CtMouseScrollUnit { kPixel, kStep120 }`；⑥ `src/event/ct_mouse_payload.h` 增 `scrollDeltaX/scrollDeltaY/scrollUnit`（带默认值，旧聚合初始化调用点零改动）。Win32/EGL 派生 override 属**实现签名**，`CtWaylandMsg::isSelfRepeat` 等平台内部 POD 字段不对外暴露，二者均不计入公共头增量，见 D10 与 §4 完整清单。**6 处全部落地：W-UI3 落地 ①⑤⑥，W-UI5 落地 ②③④（三处 `nativeDisplay` 默认参数）。**

### rev.2 → rev.3 闭合表（三项总体修正）

| 项 | 用户指出的问题 | rev.3 闭合位置与做法 |
|---|---|---|
| 1 | "替代 Qt"目标写在外面 | 本文不再把替代 Qt 作为阶段定位；根 `README.md` / `docs/status.md` / `docs/ui/README.md` / `docs/threading/README.md` / `docs/ui/16` 改为"对标/参考 Qt"的中性表述；长期动机仅保留在 `AGENTS.md` 与内部重写提案中。Qt 宿主只作为既有双跑基线继续并存。 |
| 2 | "无代码生成"原则被自己打破 | 审计确认两处冲突：UI6 的 `add_custom_command` 构建期生成 C++ 头，以及 Qt 桥文档残留的 moc 例外。rev.3 撤销 UI6 构建期生成（golden 头作为普通源码提交并由真实 `.ui` 字节一致性测试锁定），同步清理 `docs/event-system/05` 的 moc/`Q_OBJECT`/`AUTOMOC ON` 契约；`AGENTS.md` 原则 6 明确为"无构建期代码生成"。Wayland 手写 `wl_interface` 是普通源码，不引入 `wayland-scanner`。见 §2 #6、D3、V10。 |
| 3 | 闭合事件域与插件化是否冲突 | 裁定"域内闭合、源层可插拔"：宿主编译期固定 `CtEventSet`/dispatcher/trace schema；平台源（含 CMake 选择的平台实现）是源层插件，只翻译集合内载荷；新类型需宿主编译期扩展集合，二进制插件只能用预置通用载荷。见 D13、`docs/event-system/05` §3.2 契约 #5、V11。 |

### rev.1 → rev.2 闭合表（第二轮 REJECT 逐条闭合）

| 项 | 第二轮 REJECT 要点 | rev.2 闭合位置与做法 |
|---|---|---|
| 1 [P1] | `wlDisplay` 注入链断点 | D10 + §4：补齐三个精确默认参数签名、`CtRenderDeviceGl::create → CtGlContext::create → createOffscreenContext` 真实链与逐跳转发规则、公共头 4 处完整计数、派生 override 实现签名；`makeFrame(w,h,format,nativeDisplay)` + `makeFrameForWindow(...)`；`createPresentWindow` 明确存 `m_display` 并经 `nativeDisplay()` getter 供给 makeFrame；无窗口 P1/P2 传 `nullptr` |
| 2 [P1] | Qt 意图门落点错误 | D1：删除“顶层已先 find_package”不实说法；写死顶层 `:27 add_subdirectory(src/ui)` 早于 `:34 find_package`，`src/ui/CMakeLists.txt:69` 自有 `find_package`；`CRISP_UI_QT_HOST_ENABLED` 在 `:69` **之后**计算，默认 `Qt6_FOUND AND NOT CRISP_UI_WAYLAND AND NOT CRISP_UI_X11`；裸 FATAL 改为显式同开条件 + 原 `WAYLAND&&X11` 条件；六个 job 显式开关表；比较器传 `-DCRISP_UI_QT_ENABLED=${CRISP_UI_QT_HOST_ENABLED}` |
| 3 [P2] | xdg-shell 表错误签名 | D3 + D11：`get_xdg_popup` 改为真实 wire 签名 `n?ooouii`（new_id, ?object, object, object, uint, int, int）；D11 区分“使用到的 request/event 锁真实签名”与“永不调用的 `get_xdg_popup` 只锁槽数/opcode/destroy”，错误签名不得写成权威 |
| 4 [P2] | `notePlatformTime()` 状态迁移 | D5 + §4 + §5：写死每次带时间戳事件后**必须** `m_lastPlatformMs = eventMs`（`time==0` 也赋值）、`m_anchored` 建锚后恒 `true`；调用者过滤逐字对齐 `ct_x11_event_source.inl:107-119`（排除 `kConfigure/kClose/kKeymap/kRepeatInfo/kOther`），Wayland 同理排除非时间戳类型 |
| 5 [P2] | CI 日志路径不统一 | D12 + §8 + V8：删除 `build/Testing/Temporary/LastTest.log`；统一到 `ci/ci_step.sh` 用 `tee` 生成的 `Test.log`；精确 grep 同时拒绝 `***Skipped` 与 `***Not Run`；`--no-tests=error` 保留 |
| 6 [P2] | present 适配层表不全 | D11 + §4：补 `attachWindow`/`registerWindow`（仅用 `surfaceHandle`，无平台分支）、`makeFrame` 新参数与 ForWindow 包装、`presentDesc` 与 RHI6 多窗口辅助说明；`createPresentWindow()` 行改为存 `m_display` + `nativeDisplay()` getter |
| 7 [P3] | 内部一致性 | D8/D9/D10/§6：全文统一为“display 走构造参数，`CtWaylandBindings` 不含 display”；权威引用统一为 `docs/ui/09 §2 固定语义序列 + §4 日志格式/golden`；fallback 仍引用 `docs/ui/16` D9 + `tests/ui/compare_ui_x11.cmake` |
| 8 | rev.1 已闭合不回退 | D5 公式、完整 XKB 键表与核心 mapper switch、Tab×2 固定序列、`CtWaylandBindings`、完整 opcode/destroy 表、axis 序列状态、零分配口径、compositor 重复事件语义、OQ/V/W-UI 分段、§12 文档同步清单全部保留 |

### rev.1 对首轮架构审查 REJECT 的逐项闭合（保留，不回退）

| 项 | REJECT 要点 | 闭合位置与做法 |
|---|---|---|
| P1-1 | D5 公式把 epoch 抵消 | D5/§5：`offset = m_steady - milliseconds(m_platformMs)`（锚点固定、base 不含 epoch），`ts = offset + milliseconds(eventMs + m_epoch·2^32)`；D11 单测断言回绕后相对未修正路径跳变约 `2^32 ms`；说明 `CtX11TimeAnchor.m_serverMs → m_platformMs` 兼容处理 |
| P1-2 | golden/mapper 漏 Tab×2、引用错节 | W-UI1 显式加入 `src/ui/ct_input_mapper.cpp` 的 `case CtKeySourceKind::kWaylandKeySym:` 核心 TU 改动；`normalizeWaylandKeySym()` 保留 `0xff00+` 语义 keysym；OQ10/D11 驱动 `docs/ui/09 §2 + §4` 完整固定序列（Tab×2、UI7 控件、无 axis），golden 为 §4 的 15 行同形；fallback 引用 docs/ui/16 D9 / `compare_ui_x11.cmake` |
| P1-3 | EGL `wlDisplay` 凭空出现 | D1/D10/§4：事件源构造为 `CtWaylandEventSource(void* display, const CtWaylandBindings& bindings)`，display 走构造参数；GL device 创建前由窗口 `nativeDisplay()` 注入；新增 `CtWaylandBindings` POD（**不含 display**） |
| P1-4 | 手写 `wl_interface` 只列用到的槽 | D3：三张表按 xdg-shell 协议完整列出所有 request/event 槽、写死真实 opcode/签名、含 destroy request；明确 `wl_proxy_destroy()` 仅本地释放；D11 纯逻辑单测锁定表内容 |
| P1-5 | `Qt6_FOUND` FATAL 过宽、移动 find_package 多余 | D1（rev.2 修正落点）：不移动任何 `find_package`；意图门在该本地 `find_package(Qt6 ...)` 之后计算；仅显式同开才 FATAL；比较器用显式开关 |
| P1-6 | §4 骨架命名空间/声明缺失 | §4：`wayland::CtPlatformTimeAnchor` → `crisp::ui::platform::CtPlatformTimeAnchor`；补齐 `epochForTest()`；全部骨架按实际基类签名复核 |
| P2-1 | axis v5/v8 抑制不安全 | D7/§4：新增 `CtWaylandAxisSequence`，按 frame/axis_stop 定界、per-axis、含 legacy/value120 seen、`lastTime`、1000ms 有界超时；抑制对到达顺序对称；`CtWaylandMsgType` 增加 `kFrame`；D11 覆盖三种序列 |
| P2-2 | 零分配口径过宽 | §2/§7/D11/W-UI3：仅断言“回调写 ring + mapper + ring drain 到 payload 入队前”零分配，与 docs/ui/16 同口径；活跃 `CtQueue::push()`（`std::deque` 首次插入）明确不在断言范围 |
| P2-3 | present 门禁未复用 probing 入口 | D12：新 target 复用 `tests/rhi/gl_present_main.cpp` + `SKIP_RETURN_CODE 77` + `headlessSkipped()`；给出同时拒绝 `***Skipped` 与 `***Not Run` 的精确 grep；`--no-tests=error` 保留 |
| P2-4 | D11 适配层未逐函数 | D11：逐函数列出全部适配层函数（含 `attachWindow`/`registerWindow`/`makeFrame`/`presentDesc`/RHI6）的 Wayland 分支 |
| P2-5 | compositor 重复事件语义含糊 | D6：二次 press 走 `mapWaylandKey(msg, true, …)`、仅 press 置 `isAutoRepeat`、不重开定时器；`repeat_info(0,0)` 只消费 compositor 事件 |
| P2-6 | 引用错误 | 全文 `docs/ui/09 §6` → `docs/ui/09 §2 固定语义序列 + §4 日志格式/golden`；fallback 机制引用 docs/ui/16 D9 + `tests/ui/compare_ui_x11.cmake` |
| P3 | 命名不统一 | 全文 `CtWaylandMapper` 仅为自由函数集合；`kMsgRingCapacity` → `CtWaylandMsgRing::kCapacity`；keymap/state 只在 `ct_wayland_event_source.cpp` |

---

## 0. 本阶段定位

非 Win32 原生主线分两步：第一步 X11（docs/ui/16，已 `DEPLOYED_OK`），第二步即本阶段 **A 方向：Wayland 原生 UI 平台层**。它承接两条已落地链路：

1. **UI 平台层**（docs/ui/16）：窗口契约、输入映射、事件源、`CtEventLoop` 接入、X11/Qt 控件树双跑；
2. **Linux 窗口 present**（docs/ui/13 §16–17）：不透明句柄 + generation、EGL 平台分支、surfaceless-first 回退、env 隔离。

本阶段建立 Wayland 的**窗口 + 输入 + 事件源 + 共享时间锚点 + EGL wayland present**，与 X11/Qt/Win32 三条既有路径并存、互不替代；Qt 宿主继续作为双跑基线使用，本提案不承载任何对外"替代 Qt"目标。遵循 AGENTS「无构建期代码生成」：核心协议用 libwayland 头的 `wl_interface`，xdg-shell 用本模块**完整手写**的接口表 + `wl_proxy_marshal_flags()`，不引入 `wayland-scanner` / `wayland-protocols` XML 生成步骤。

---

## 1. 目标与非目标

### 1.1 目标（G1–G8）

| 编号 | 目标 | 判据 |
|------|------|------|
| G1 | 公共 UI 层零 Wayland 头依赖 | `grep -rn -E 'wayland(-client|-egl)?\.h|xkbcommon' src/ui src/platform --include='*.h' --exclude-dir=wayland` 为空（`.cpp` 白名单见 D2） |
| G2 | CMake 可选启用且不影响既有行为 | `CRISP_UI_WAYLAND` 默认 OFF；Win32/X11/Qt job 显式 OFF；Wayland job 显式 ON 且不安装 Qt；意图门 `CRISP_UI_QT_HOST_ENABLED` 在 `src/ui/CMakeLists.txt` 的本地 `find_package(Qt6 ...)` 之后显式配置 |
| G3 | 复用 `CtPlatformWindow` 接口 | `CtPlatformWindowWayland` 实现 `surfaceSize/show/hide/eventSource`，无新增虚函数 |
| G4 | 复用唯一映射边界 | `kWaylandKeySym = 3` → `mapKeyToCt()` 共享语义表；鼠标 mask 复用 `CtMouseButtons`；不建第三套表 |
| G5 | 复用已验证时间算法 | X11/Wayland 共用 `CtPlatformTimeAnchor` + `convertPlatformTime()`，严格 `> 2^31` 回绕，回绕修正产生约 `2^32 ms` 时间戳跳变 |
| G6 | 回调驱动事件源零分配接入 | 固定容量 `CtWaylandMsgRing::kCapacity = 256` 环形队列；`needsPollingWakeup()==true`；16ms 唤醒；`eventSetId()` 断言；drop trace |
| G7 | 双跑语义一致 | `dual_run_ui_wayland` 与 Qt 日志逐字节一致（timestamp/text 排除）；无 Qt 走 golden trace fallback，序列含 Tab×2、无 axis |
| G8 | Wayland EGL present | `EGL_PLATFORM=wayland` + `eglGetPlatformDisplayEXT`，wlDisplay 由窗口显式注入；不新增第三个 GPU 开关；env 隔离不影响 `linux-gl`/`linux-gl-present` |

### 1.2 非目标

| 项 | 理由 |
|----|------|
| wayland-scanner / wayland-protocols 构建期生成 | AGENTS 原则 6 硬约束；默认方案见 D3，替代方案仅列为开放问题 OQ1。UI6 历史构建期生成已在 rev.3 同步撤销（见 §2 #6） |
| 第三套按键/按钮语义表 | 全部归一化后进入 `mapKeyToCt()` 与 `CtMouseButtons` |
| 文本输入 / IME / 剪贴板 / DnD | 沿用 docs/ui/16 D12：text 字节不进双跑比较；本阶段 keysym 只映射语义 |
| 多窗口 / 多屏 / DPI 缩放 | UI3 首版单窗口/单 UI 线程不变量（RHI6 present 多窗口辅助仅限同一 wl_display 的 surface 记录） |
| 修改 Win32/X11/Qt 既有行为 | 双跑基线冻结；X11 helper 迁移是等价重构（W-UI1 回归子步骤） |
| 客户端主动激活协议 | 最小手写 xdg-shell 不含 `xdg_activation_v1`；仅观察 configure 的 activated 状态（OQ4） |
| 触摸手势 / 平板 | `axis_relative_direction` 仅记录 trace，不映射手势语义 |

---

## 2. 设计原则与硬约束

1. **类型安全第一**：`poll()` 先断言 `queue.eventSetId() == CtTypeKey<EventSet>::value()`，再 `static_cast<CtQueue<EventSet>&>` 强类型 push；结果用 `CtInputMapperResult` variant，无 int kind 魔数。
2. **可观测性内置**：未知 keysym、激活期丢弃、环形队列溢出、v5/v8 axis 双计抑制、xdg 表 opcode 锁定，统一走 `CtQueue::recordAsyncDrop()` 与固定容量计数访问器。
3. **所有权明确**：`CtPlatformWindowWayland` 独占 `wl_display*` / `wl_surface*` / xdg 对象 / `wl_egl_window*`；事件源与 EGL 只借用；POD 句柄带 magic + generation。
4. **线程规则显式**：全部回调只在 UI 线程的 `wl_display_dispatch*()` 内触发；回调只写环形队列，不 push、不分配、不加锁（UI 线程亲和）。
5. **零分配口径（与 docs/ui/16 一致）**：断言范围严格限定为“libwayland 回调写 ring → `mapWaylandMouse/mapWaylandKey` → `poll()` 排空 ring 至 payload 构造完成、**尚未调用 `CtQueue::push()`**”这一段；`CtQueue::push()` 内部 `std::deque` 首次插入可能分配，**明确不在零分配断言范围**。
6. **无构建期代码生成**：CMake 不生成 C++ 源码（AGENTS 原则 6 已同步澄清）；xdg-shell 接口手写并通过编译进普通 `.cpp` 的静态表落地；UI6 已撤销 `add_custom_command` 生成头，golden 头是经审计提交的普通源码；C++17；`.h/.cpp` 严格分离；公开 API 英文 Doxygen；`m_` / `s_` / `k` 命名；无裸 `new/delete`、无 C 风格 cast、不用 `std::filesystem`。

---

## 3. 架构决策 D1–D12

### D1：命名空间、目录与 CMake 门控

- 新增子命名空间 `crisp::ui::wayland`（平台实现）与 `crisp::platform`（共享 POD，与 `CtX11WindowHandle` 同层）；目录 `src/ui/platform/wayland/`：

  ```
  ct_wayland_types.h/.cpp              CtWaylandMsg / CtWaylandBindings / CtWaylandAxisSequence /
                                       CtWaylandMsgRing / 原生辅助函数（.cpp 含 wayland-client.h）
  ct_wayland_mapper.h/.cpp             normalizeWaylandKeySym / mapWaylandMouse / mapWaylandKey
                                       （自由函数集合，无 Wayland/xkbcommon 头）
  ct_wayland_xdg_shell.h/.cpp          完整手写 wl_interface 三张表 + marshal/事件解析（.cpp 含 wayland-client.h）
  ct_wayland_event_source.h/.inl/.cpp  CtWaylandEventSource<EventSet>（.cpp 含 wayland-client.h + xkbcommon）
  ct_platform_window_wayland.h/.cpp    CtPlatformWindowWayland（.cpp 含 wayland-client.h + wayland-egl.h）
  src/platform/ct_wayland_window_handle.h/.cpp   CtWaylandWindowHandle POD + 校验助手
  src/ui/platform/ct_time_anchor.h/.cpp          共享时间锚点（零 Wayland/X11 头）
  ```

- `option(CRISP_UI_WAYLAND "Build the Wayland native UI platform layer" OFF)`，仅当 `CRISP_UI_WAYLAND AND UNIX AND NOT APPLE` 时加入上述 TU 并链 `Wayland::Client`（pkg-config 查找 `wayland-client`），定义 `CRISP_UI_WAYLAND`。
- **Qt 意图门（rev.2 落点修正，W-UI1 实装澄清）**：**不存在“顶层已先 find_package”这一前提**。真实顺序是：顶层 `CMakeLists.txt:27` 先 `add_subdirectory(src/ui)`，直到 `CMakeLists.txt:34` 才 `find_package(Qt6 COMPONENTS Core Gui QUIET)`；而 `src/ui/CMakeLists.txt` 有自己的 `find_package(Qt6 COMPONENTS Core Gui QUIET)`（其注释明确该子目录在顶层探测之前加入，必须自行探测，属 idempotent cache hit）。因此**不移动任何 `find_package`**，`CRISP_UI_QT_HOST_ENABLED` 必须在该本地 `find_package` **之后**计算。判据是**实际生效的 UNIX 原生平台**，而不是裸 `CRISP_UI_X11` 选项：Windows 上该选项虽默认 ON 但不参与平台分支，Win32 与 Qt host 必须继续共存（W-UI1 本地回归曾证明裸选项公式会打断 `dual_run_ui_qt` 链接）。

  ```cmake
  # src/ui/CMakeLists.txt — AFTER the local find_package(Qt6 COMPONENTS Core Gui QUIET)
  if(UNIX AND NOT APPLE AND (CRISP_UI_WAYLAND OR CRISP_UI_X11))
      set(CRISP_UI_NATIVE_PLATFORM_ACTIVE ON)
  else()
      set(CRISP_UI_NATIVE_PLATFORM_ACTIVE OFF)
  endif()
  if(Qt6_FOUND AND NOT CRISP_UI_NATIVE_PLATFORM_ACTIVE)
      set(CRISP_UI_QT_HOST_DEFAULT ON)
  else()
      set(CRISP_UI_QT_HOST_DEFAULT OFF)
  endif()
  option(CRISP_UI_QT_HOST_ENABLED
         "Build the Qt-host UI branch explicitly" ${CRISP_UI_QT_HOST_DEFAULT})

  # 仅“显式打开 Qt host”与生效的 UNIX 原生平台同开才 FATAL
  if(CRISP_UI_QT_HOST_ENABLED AND CRISP_UI_NATIVE_PLATFORM_ACTIVE)
      message(FATAL_ERROR
          "CRISP_UI_QT_HOST_ENABLED=ON is mutually exclusive with "
          "an active CRISP_UI_WAYLAND/CRISP_UI_X11 platform; pass "
          "-DCRISP_UI_QT_HOST_ENABLED=OFF")
  endif()
  # 原生平台互斥条件保留（仅 UNIX 有效）
  if(UNIX AND NOT APPLE AND CRISP_UI_WAYLAND AND CRISP_UI_X11)
      message(FATAL_ERROR
          "CRISP_UI_WAYLAND and CRISP_UI_X11 are mutually exclusive; "
          "CRISP_UI_X11 defaults to ON, pass -DCRISP_UI_X11=OFF explicitly")
  endif()
  ```

  仅有 Qt 依赖但意图门为 OFF（或生效的 UNIX 原生平台已开启）时配置继续；裸 `Qt6_FOUND` 不再触发 FATAL。比较器一律使用 `-DCRISP_UI_QT_ENABLED=${CRISP_UI_QT_HOST_ENABLED}`，而非 `${Qt6_FOUND}`；`tests/ui/CMakeLists.txt` 的 Qt mapper/dual 目标同样按该显式开关注册。

- **每个 CI job 的显式开关值（rev.2 补全）**：

  | job（workflow） | `CRISP_UI_WAYLAND` | `CRISP_UI_X11` | `CRISP_UI_QT_HOST_ENABLED` | 说明 |
  |---|---|---|---|---|
  | `linux-headless`（portable.yml；quality.yml 的 sanitizers/matrix/repeat 同构） | `OFF` | `OFF`（既有） | `ON` | 安装 `qt6-base-dev`，Qt host 双跑必开 |
  | `linux-gl`（portable.yml） | `OFF` | `OFF`（既有） | `OFF` | EGL surfaceless，全局 env 不变 |
  | `linux-gl-present`（portable.yml） | `OFF` | `ON`（既有） | `OFF` | X11 present，`EGL_PLATFORM=x11` 不变 |
  | `linux-ui-native`（portable.yml） | `OFF` | `ON`（既有） | `OFF` | X11 UI 双跑，xvfb 不变 |
  | `linux-wayland-ui`（新） | `ON` | `OFF` | `OFF` | headless weston，不装 `qt6-base-dev` |
  | `linux-gl-wayland-present`（新） | `ON` | `OFF` | `OFF` | `EGL_PLATFORM=wayland`，不装 Qt |

  既有 job 全部显式追加 `-DCRISP_UI_WAYLAND=OFF`，并按上表显式给出 `CRISP_UI_QT_HOST_ENABLED`；选项名全项目唯一；`nativeDisplay` 是默认参数，不是新开关。

### D2：类清单与 TU 头依赖边界

类/类型清单：`CtWaylandMsg`、`CtWaylandBindings`（**不含 display**）、`CtWaylandAxisSequence`、`CtWaylandMsgRing`、`CtWaylandConnection`（W-UI1 registry/connection 结果：owned display + compositor + seat，由 `connectWayland()` / `disconnectWayland()` 管理）、`CtWaylandMapper`（**自由函数集合 + 归一化助手，不是 class**）、`CtWaylandEventSource<EventSet>`、`CtPlatformWindowWayland`、`CtWaylandWindowHandle`（POD）、`CtWaylandTimeAnchor`（= 共享 `CtPlatformTimeAnchor` 别名）、共享助手 `notePlatformTime()` / `convertPlatformTime()`。keymap / `xkb_state` 只在 `ct_wayland_event_source.cpp` 创建与持有，其它 TU 不出现。W-UI2 窗口采用/内嵌连接结果后成为 display 与 globals 的唯一所有者，不得再 `wl_display_connect()` 第二份 display。

| 头 | `<wayland-client.h>` | `<wayland-egl.h>` | `<xkbcommon/xkbcommon.h>` |
|----|:---:|:---:|:---:|
| 任何 `.h` / `.inl` | 否 | 否 | 否 |
| `ct_wayland_types.cpp` | 是 | 否 | 否 |
| `ct_wayland_mapper.cpp` | 否 | 否 | 否 |
| `ct_wayland_xdg_shell.cpp` | 是 | 否 | 否 |
| `ct_wayland_event_source.cpp` | 是 | 否 | **是**（唯一 keymap/state 持有者） |
| `ct_platform_window_wayland.cpp` | 是 | 是 | 否 |
| `src/rhi/gl/egl/ct_gl_platform_egl.cpp` | 否（仅 `void*`） | 是（`CRISP_RHI_EGL_WAYLAND` 守卫） | 否 |

公共头只出现 `void*` / `std::uintptr_t` / `std::uint32_t` / 项目自有枚举；mapper 只接收已归一化的 `std::uint32_t` keysym。

### D3：无构建期代码生成（完整 xdg-shell 槽表）

- **原则边界**：AGENTS 原则 6 禁止的是构建期由工具生成 C++ 源码（moc/qmake/`wayland-scanner`/`add_custom_command`），不是禁止开发者手写 ABI 表。本文的 `wl_interface` 数组是普通 C++ 静态常量，随 `ct_wayland_xdg_shell.cpp` 编译；没有输入 DSL/XML、没有生成器目标、没有 build 目录头产物，因此不构成代码生成。UI6 曾以 `add_custom_command` 生成头，rev.3 已撤销并改为已提交的普通源码头（见 §2 #6、V10）。
- **核心协议**：`#include <wayland-client.h>` 提供的 `wl_registry` / `wl_compositor` / `wl_surface` / `wl_seat` / `wl_pointer` / `wl_keyboard` / `wl_callback` 接口表直接使用，不生成。
- **xdg-shell**：`ct_wayland_xdg_shell.cpp` 内手写三张静态 `wl_interface`，**按 xdg-shell v6 协议完整列出所有 request/event 槽**，未用槽写真实 wire 签名占位，opcode 即数组下标，写死真实签名（`n`=new_id、`o`=object、`?o`=nullable object、`s`=string、`u`=uint、`i`=int、`a`=array）。`types` 数组留 `nullptr`：所有 `new_id` 调用由真实五参 API `wl_proxy_marshal_flags(proxy, opcode, &targetInterface, version, flags, ...)` 显式传入接口，其中 `version` 取 `wl_proxy_get_version(proxy)`；object 参数只写 id，wire 编码不变。四参写法是错误伪签名，禁止复制。

  ```cpp
  // xdg_wm_base v6 — requests: destroy(0), create_positioner(1),
  // get_xdg_surface(2), pong(3); events: ping(0).
  const wl_message kWmBaseRequests[] = {
      {"destroy",           "",  nullptr}, // opcode 0, destructor
      {"create_positioner", "n", nullptr}, // opcode 1, unused placeholder (real sig: n)
      {"get_xdg_surface",   "no",nullptr}, // opcode 2, used (real sig: no)
      {"pong",              "u",  nullptr}, // opcode 3, used on ping (real sig: u)
  };
  const wl_message kWmBaseEvents[] = {
      {"ping", "u", nullptr},              // opcode 0, used (real sig: u)
  };
  const wl_interface kWmBaseInterface = {
      "xdg_wm_base", 6, 4, kWmBaseRequests, 1, kWmBaseEvents, nullptr};

  // xdg_surface v6 — requests: destroy(0), get_xdg_toplevel(1),
  // get_xdg_popup(2), ack_configure(3); events: configure(0).
  const wl_message kSurfaceRequests[] = {
      {"destroy",           "",       nullptr}, // opcode 0, destructor
      {"get_xdg_toplevel",  "n",      nullptr}, // opcode 1, used (real sig: n)
      // opcode 2 is NEVER called by this module. Its REAL wire signature is
      // "n?ooouii": new_id, ?object(parent), object(seat), object(parent_surface),
      // uint(serial), int(x), int(y). Do NOT substitute a shorter placeholder
      // as if it were authoritative; D11 locks only slot/opcode/destroy for this
      // one entry (see D11 item 5 for the used-vs-unused distinction).
      {"get_xdg_popup",     "n?ooouii",nullptr},
      {"ack_configure",     "u",       nullptr}, // opcode 3, used (real sig: u)
  };
  const wl_message kSurfaceEvents[] = {
      {"configure", "u", nullptr},         // opcode 0, used (real sig: u)
  };
  const wl_interface kXdgSurfaceInterface = {
      "xdg_surface", 6, 4, kSurfaceRequests, 1, kSurfaceEvents, nullptr};

  // xdg_toplevel v6 — requests 0..13 (destroy included);
  // events 0 configure / 1 close / 2 configure_bounds / 3 wm_capabilities.
  const wl_message kToplevelRequests[] = {
      {"set_parent",        "?o",  nullptr}, // 0
      {"set_title",         "s",   nullptr}, // 1, used
      {"set_app_id",        "s",   nullptr}, // 2, unused placeholder
      {"show_window_menu",  "ouii",nullptr}, // 3, unused placeholder
      {"move",              "ou",  nullptr}, // 4, unused placeholder
      {"resize",            "ouu", nullptr}, // 5, unused placeholder
      {"set_max_size",      "ii",  nullptr}, // 6
      {"set_min_size",      "ii",  nullptr}, // 7
      {"set_maximized",     "",    nullptr}, // 8
      {"unmaximize",        "",    nullptr}, // 9
      {"set_fullscreen",    "?o",  nullptr}, // 10
      {"unset_fullscreen",  "",    nullptr}, // 11
      {"set_minimized",     "",    nullptr}, // 12
      {"destroy",           "",    nullptr}, // 13, destructor (since v5)
  };
  const wl_message kToplevelEvents[] = {
      {"configure",         "iiia",nullptr}, // 0, used
      {"close",             "",    nullptr}, // 1, used
      {"configure_bounds",  "ii",  nullptr}, // 2, unused placeholder
      {"wm_capabilities",   "a",   nullptr}, // 3, unused placeholder
  };
  const wl_interface kXdgToplevelInterface = {
      "xdg_toplevel", 6, 14, kToplevelRequests, 4, kToplevelEvents, nullptr};
  ```

- **destroy 语义写死**：`wl_proxy_destroy()` 只做本地 proxy 释放、**不发 wire**；要发送 destroy request 必须调用真实五参 API `wl_proxy_marshal_flags(proxy, /*destroy opcode*/, nullptr, wl_proxy_get_version(proxy), WL_MARSHAL_FLAG_DESTROY)`，该 flag 同时释放 proxy，之后**不得再** `wl_proxy_destroy()`。`xdg_toplevel.destroy` 自 v5 起存在；proxy 版本 < 5 时只走本地 `wl_proxy_destroy()`，两条路径互斥。窗口析构按 `xdg_toplevel.destroy → xdg_surface.destroy → xdg_wm_base.destroy → 本地残留 wl_proxy_destroy()` 顺序执行。
- `version` 由 `wl_proxy_get_version()` 读取；绑定时 `min(compositorVersion, 6)`，能力降级不误用高位 opcode。事件用 `wl_proxy_add_listener()` + 手写 dispatcher。
- 不引入 `wayland-scanner`、`wayland-protocols` XML、任何 `add_custom_command`/`configure_file` 生成步骤；`wayland-protocols` 仅在 CI apt 列表出现以满足系统依赖，不参与构建（见 OQ1）。

### D4：`CtWaylandMsg` 与固定容量环形队列

- `CtWaylandMsg` 纯值语义，无 wayland 类型：`type/time/x/y/state/keySym/keyCode/button/axisValue/axisValue120/axisSource/axis/serial`。`wl_fixed_t` 坐标在原生 TU 内经 `wl_fixed_to_int()` 转为 `std::int32_t` 后写入。
- 环形队列容量统一为 `CtWaylandMsgRing::kCapacity = 256`（**不再使用 `kMsgRingCapacity` 这一自由常量**）：`m_ring[kCapacity]`、`m_head`、`m_tail`、`m_dropped`。libwayland 回调只调用 `CtWaylandMsgRing::push()`；满时 `++m_dropped` 并在 `poll()` 中 `recordAsyncDrop(CtTypeKey<EventSet>::value())`，绝不扩容或 `new`。

### D5：共享时间锚点与 X11 迁移（rev.2 状态迁移写死）

- 新增 `crisp::ui::platform::CtPlatformTimeAnchor { m_steady, m_platformMs, m_epoch, m_lastPlatformMs, m_anchored }`。

- **`notePlatformTime(CtPlatformTimeAnchor& anchor, std::uint32_t eventMs)` 状态迁移写死**：

  1. **首事件**（`!m_anchored`）：`m_steady = steady_clock::now()`、`m_platformMs = eventMs`、`m_epoch = 0`、`m_lastPlatformMs = eventMs`、`m_anchored = true`。
  2. **此后**（`m_anchored == true`，恒 true，不再回退）：仅当 `eventMs < m_lastPlatformMs && (m_lastPlatformMs - eventMs) > 0x8000'0000u` 才 `++m_epoch`；严格大于，等于 `2^31` 不回绕；`time == 0` 是合法回绕后值，**不得跳过检测**。
  3. **每次带时间戳事件处理完，无条件执行 `m_lastPlatformMs = eventMs`**（包括 `eventMs == 0`、包括发生回绕的那一次）；不允许出现“本地变量存了但没写回锚点”的断点。
  4. `deactivate()` 不重置 `m_anchored`；仅 `setTimeAnchorForTest()` 可显式重设锚点，供单测确定性注入。

- **调用者过滤规则对齐 `src/ui/platform/x11/ct_x11_event_source.inl:107-119`**：只有携带 compositor/server 时间戳的消息类型才调用 `notePlatformTime()`；`kConfigure` / `kClose` / `kKeymap` / `kRepeatInfo` / `kOther` 不携带时间戳，必须排除；Wayland 的 `kFrame` / `kEnter` / `kLeave` / `kAxisValue120` 在 wire 上同样**没有 time 参数**（默认 0 不是真实时间，若进入锚点会伪造 2^32 跳变），同样排除；其余类型（含 `time==0`）一律进入锚点更新：

  ```cpp
  // Wayland: these types carry NO compositor timestamp in the wire protocol.
  // time == 0 on a timestamped type is a LEGAL post-wrap value: it must NOT
  // skip wrap detection nor the unconditional m_lastPlatformMs write-back.
  if (msg.type != wayland::CtWaylandMsgType::kConfigure &&
      msg.type != wayland::CtWaylandMsgType::kClose &&
      msg.type != wayland::CtWaylandMsgType::kKeymap &&
      msg.type != wayland::CtWaylandMsgType::kRepeatInfo &&
      msg.type != wayland::CtWaylandMsgType::kOther &&
      msg.type != wayland::CtWaylandMsgType::kFrame &&
      msg.type != wayland::CtWaylandMsgType::kEnter &&
      msg.type != wayland::CtWaylandMsgType::kLeave &&
      msg.type != wayland::CtWaylandMsgType::kAxisValue120) {
      notePlatformTime(m_anchor, msg.time);
  }
  ```

  X11 同构代码排除 `kConfigureNotify` / `kDeleteRequest` / `kOther`，字段 `m_lastServerMs → m_lastPlatformMs` 机械改名；两平台共用同一 helper 与同一过滤语义。Wayland 对其它非时间戳消息类型同理排除。

- **`convertPlatformTime()`**：锚点固定，**base 不含 epoch**：

  ```
  offset = anchor.m_steady - milliseconds(anchor.m_platformMs);
  ts     = offset + milliseconds(eventMs + anchor.m_epoch · 2^32);
  ```

  rev.0 旧式 `offset = anchorSteady - milliseconds(platformMs + epoch·2^32)` 会把 epoch 抵消，已废弃。回绕后相对“未加 epoch 的朴素换算”时间戳跳变约 `2^32 ms`，D11 单测必须断言该跳变量而非只查 `m_epoch`。

- `CtWaylandTimeAnchor` = `CtPlatformTimeAnchor` 别名；`CtX11TimeAnchor` 在 W-UI1 迁移期也改为同一别名。
- **`m_serverMs → m_platformMs` 兼容处理**：X11 旧结构字段 `m_serverMs` 与共享字段 `m_platformMs` 同为“server 32-bit 毫秒”，语义一一对应，迁移时机械改名即可；所有 X11-only test hook（`setTimeAnchorForTest`、`epochForTest` 等）同步改用 `m_platformMs`；别名切换后无需兼容 shim，X11 仍用 `PropertyNotify.time` 获取 `serverNowMs`，换算结果必须字节等价。X11 回归是 W-UI1 的可独立回退子步骤。
- Wayland 事件时间是 32-bit ms、纪元由 compositor 决定：首次带时间戳事件回调进入时建锚；`wl_callback.done` 的 `callback_data` 是 serial，**不得**当时间用。单调时钟对齐快路径列为 OQ2。

### D6：键盘语义与 compositor 重复事件

- `CtKeySourceKind` 新增 `kWaylandKeySym = 3`（公共头增量之一）。
- keymap/state 只在 `wl_keyboard.keymap` 事件创建一次（`xkb_keymap_new_from_string` + `xkb_state_new`），后续 keymap 更新才替换；绝不按 key 事件创建。`key` 事件用 `xkb_state_update_key(state, evdevCode + XKB_KEYCODE_OFFSET, ...)`。
- `normalizeWaylandKeySym()`：`a–z → A–Z`；其他 ASCII `0x20–0x7E` 原样； **`0xff00+` 的非 ASCII 语义 keysym（Tab/F1–F12/方向/Enter 等）原样保留，不再一律变 0**；其余（如 Unicode keysym）返回 0 → `kUnknown` → `recordAsyncDrop(CtTypeKey<CtKeyPayload>::value())`。随后 `mapKeyToCt(kWaylandKeySym, normalized)`。
- 自研 auto-repeat 与 compositor 重复事件语义**写死**：
  1. 首次 press（键不在 pressed 集合）：`mapWaylandKey(msg, false, rawMods)`，加入 pressed 集合，若 `repeat_info(rate, delay)` 中 `rate > 0 && delay > 0` 才启动该键的定时器；
  2. 二次 press（键已在 pressed 集合，即 compositor 投递的重复）：**直接走 `mapWaylandKey(msg, true, rawMods)`**，仅该 press 路径把 `CtKeyPayload::isAutoRepeat` 置 true；**不重开/不重置定时器**；
  3. 自研定时器到期注入的重复同样走 `mapWaylandKey(msg, true, rawMods)`；
  4. release 清 pressed 集合并撤销该键定时器，release 恒传 `isAutoRepeat = false`；
  5. `repeat_info(0,0)` 表示禁用自研 repeat：**不启动任何定时器**，compositor 发来的重复事件仍被消费并按第 2 条映射（只消费事件，不再定时）。
- 修饰键：`XKB_STATE_MODS_EFFECTIVE` → `CtModifiers`（Shift/Control/Alt/Super）；`XKB_STATE_CONSUMED_EFFECTIVE` 只用于 keysym 归一化与 trace，不进 payload。`CtKeyPayload::text` 留空（与 Win32/X11 D12 一致）。

### D7：鼠标按钮与 axis v5/v8 兼容（rev.1 对称抑制）

- `wl_pointer.button` 的 `BTN_LEFT/RIGHT/MIDDLE/SIDE/EXTRA` → `CtMouseButtons::kPrimary/kSecondary/kMiddle/kX1/kX2`；held 状态由事件源固定数组维护，`mapWaylandMouse()` 接收强类型 mask；双击复用 `isDoubleClick()`（`kWaylandDoubleClickGap=500ms`、`kWaylandDoubleClickDistance=4px`，单测锁定；双跑序列只含单击，无双击、无 axis）。
- axis 版本策略：`wl_proxy_get_version(pointer)`：

  | 版本 | 事件 | 策略 |
  |---|---|---|
  | v5–v7 | `axis`（wl_fixed 像素值）+ `axis_source` + `axis_stop` + `frame` | 老路径：像素增量直接进 payload |
  | ≥ v8 | 增加 `axis_value120` | 120 单位 = 1 个滚轮档；同序列按“先到者胜”抑制另一路，避免双计 |
  | ≥ v9 | `axis_relative_direction` | 只记 trace，不改映射 |

- 新增 `CtWaylandAxisSequence` 状态（定义见 §4）：按 `frame` / `axis_stop` 定界，**per-axis** 维护 `m_legacySeen` / `m_value120Seen` / `m_lastTime`；自上一事件起 **1000ms 有界超时**也强制结束序列（覆盖缺 `axis_stop` 的 compositor）。
- **抑制规则对到达顺序对称**：同一序列同一轴，若先见 value120 则忽略后续 legacy `axis`；若先见 legacy 则忽略后续 value120；不因到达先后改变胜者判定。`frame`/`axis_stop`/超时结束序列时清 seen 标志，下一序列重新判定。
- `CtWaylandMsgType` 增加 `kFrame`（用于 `wl_pointer.frame`），事件源在 `poll()` 中据此推进序列状态。
- `axis_source == kWheel` → 离散档语义；`kFinger` → 连续像素语义；未知源按像素处理。归一化结果用核心类型 `crisp::input::CtMouseScrollUnit { kPixel, kStep120 }` 标记并写入 `CtMousePayload` 的 `scrollDeltaX/scrollDeltaY/scrollUnit` 字段（非 axis 鼠标事件这三个字段保持零/默认 `kPixel`）。

### D8：事件源与轮询

- libwayland 回调驱动：注册表绑定 `wl_compositor` / `wl_seat` / `xdg_wm_base`；窗口把 seat/pointer/keyboard/xdg_surface/xdg_toplevel 填入 `CtWaylandBindings`，并把 `m_nativeHandle.m_display`（`wl_display*`）**作为独立构造参数**传给 `CtWaylandEventSource(void* display, const CtWaylandBindings& bindings)`；**display 走构造参数，`CtWaylandBindings` 不含 display 字段**。`xdg_surface.configure` / `xdg_toplevel.close` 注册监听器。**回调只做一件事**：把 `CtWaylandMsg` 写入 `CtWaylandMsgRing::kCapacity = 256` 环形队列（不 push、不分配、不加锁）。
- `CtWaylandEventSource<EventSet>::poll()` 顺序：①守卫 `m_active && m_display != nullptr`；②断言 `queue.eventSetId() == CtTypeKey<EventSet>::value()`（失败 assert + return）；③回放激活期固定容量缓存并上报丢弃计数；③′自研 `fireDueRepeats()` 在 pump 之前注入重复（携带 `CtWaylandMsg::isSelfRepeat`，保证 compositor 同批 release 不会把自研 repeat 误判为首次 press、不重开定时器）；④`wl_display_flush()` → `wl_display_get_fd()` + POSIX `poll(fd, POLLIN, 0)` → `wl_display_dispatch_pending()`（必要时 `wl_display_dispatch()` 读 fd）→ 再 `flush()`；⑤排空 ring，按 D5 过滤调用 `notePlatformTime()`，再 `advanceAxisSequence()` / `mapWaylandMouse/mapWaylandKey` → `CtInputMapperResult` → `std::visit` → `static_cast<CtQueue<EventSet>&>(queue).push(broadcast, CtEvent<T>(kSystem, payload))`（签名逐字对齐 X11/Win32，空 `weak_ptr` 广播）；⑥未知 key / 激活丢弃 / 环形溢出 → `recordAsyncDrop()`。**步骤⑤的 `push()` 不计入零分配断言**（见 §2 口径）。
- `needsPollingWakeup() == true`：`CtEventLoop` 因而在队列空时用 16ms 定时等待；源内 `poll()` 走 **0ms** 就绪探测以免与多源定时等待叠加；组合最坏唤醒延迟 16ms。POLLERR/POLLHUP → `deactivate()` + drop 计数。

### D9：窗口生命周期、activation 与句柄

- 构造：窗口采用 W-UI1 的 `connectWayland()` 结果（等价于 `wl_display_connect(nullptr)` → registry 监听 + `wl_display_roundtrip()` 绑定 `wl_compositor` / `wl_seat`，W-UI2 再绑定 `xdg_wm_base`）→ `wl_surface` → `xdg_wm_base_get_xdg_surface` → `xdg_surface_get_xdg_toplevel` → `set_title` → configure 监听 → 初始 `wl_surface_commit()`。窗口是 `CtWaylandConnection` 的唯一所有者；把 seat/pointer/keyboard/xdg_surface/xdg_toplevel 填入 `CtWaylandBindings`，**把 `m_nativeHandle.m_display`（`wl_display*`）作为构造参数**独立交给事件源；**display 不打包进 `CtWaylandBindings`**。EGL 侧经注入的 `nativeDisplay` 得到同一份 display，事件源与 EGL 都不自行 `wl_display_connect()` 第二份 display。
- 尺寸与提交：`surfaceSize()` 取**最近一次 `xdg_surface.configure`** 的 width/height（0 表示维持当前尺寸）；顺序严格 `configure` → `xdg_surface_ack_configure(serial)` → `wl_egl_window_resize()`（若已创建）→ `wl_surface_commit()`。
- `show()` / `hide()`：`show()` 附加/重提交 surface；`hide()` attach nullptr 后 commit，并置 `m_visible=false`（不销毁窗口以保留 generation）。activation 为**入站**：从 `xdg_toplevel.configure` 的 activated state 读取，暴露具体类的 `isActive()`；`xdg_toplevel.close` 置 `m_closeRequested`（X11 `closeRequested()` 同构），两者均不注入 UI EventSet。
- `wl_egl_window` **懒创建**：仅在 EGL wayland display 选中且首次 `createSurface()` 时 `wl_egl_window_create()`；随 configure resize；设备/context 析构前 `wl_egl_window_destroy()`。
- `CtWaylandWindowHandle` POD：`m_magic` / `m_generation`（进程内 atomic 分配）/ `m_display`、`m_surface`、`m_eglWindow`（借用 `void*`，后者可为 null），置于 `src/platform/`，英文 Doxygen 明确「借用、不得释放、窗口析构后失效」。消费端固定校验顺序：非空 → 对齐 → 低地址阈值拒绝 → `m_magic` → `m_surface != 0`（伪句柄 `0x1`/`0x1234` 在解引用前拒绝）。
- 析构序：窗口 dtor 先 `eventSource()->deactivate()`，再 `CtEventLoop::current()->detachSource(source)`（`std::shared_ptr<CtEventSource>` 值参，逐字同 docs/ui/16 D2），随后按 D3 的 destroy request 顺序销毁 xdg 对象、`wl_egl_window_destroy()`、`wl_surface_destroy()`、`wl_display_disconnect()`。
- 未启用 EGL（或 wayland display 未选中）时与 docs/ui/13 A-D4 降级语义一致：surface API 返回 `kSurfaceNotAttached` / 伪句柄，非 surface API 返回 `kUnsupportedOperation`。

### D10：EGL wayland 分支与显式 wlDisplay 注入（rev.2 全链补齐）

- 仅 `UNIX AND NOT APPLE AND CRISP_UI_WAYLAND` 时给 EGL TU 定义 `CRISP_RHI_EGL_WAYLAND`（与 `CRISP_RHI_OPENGL` 组合），**不新增第三个 GPU 开关**。

- **完整转发链（真实调用链，逐跳写明）**：

  ```
  CtRenderDeviceGl::create(desc, err, nativeDisplay)
    → device->m_ctx.create(device->m_impl->api, err, nativeDisplay)
      → m_platform->createOffscreenContext(3, 3, err, nativeDisplay)
        → CtGlPlatformEgl::createOffscreenContext(..., nativeDisplay)
             → eglGetPlatformDisplayEXT(EGL_PLATFORM_WAYLAND_EXT, nativeDisplay, nullptr)
  ```

  每一跳只把 `nativeDisplay` 原样向下转发，**不存在任何本地 `void*` 存储后丢失的路径**；Win32 派生在第二跳末尾忽略该值。

| 跳 | 精确签名 | 文件清单 | 转发规则 |
|---|---|---|---|
| 1 | `static std::unique_ptr<CtRenderDeviceGl> create(const CtRhiDeviceDesc& desc, CtRhiError& err, void* nativeDisplay = nullptr) noexcept;` | `src/rhi/gl/ct_render_device_gl.h` / `ct_render_device_gl.cpp` | 原 `create` 体（desc 校验 / I1 / `make_shared` / `m_impl` / `surfaces.reserve` / `m_ctx.create` / bootstrap / stream objects / 注册）逐字不变，仅把 `nativeDisplay` 作为第 3 实参原样传给第 2 跳 |
| 2 | `bool create(CtGlApi& api, CtRhiError& err, void* nativeDisplay = nullptr) noexcept;` | `src/rhi/gl/ct_gl_context.h` / `ct_gl_context.cpp` | `createGlPlatform()` 成功后调用 `m_platform->createOffscreenContext(3, 3, err, nativeDisplay)`；随后 `glResolve(api, *m_platform)`、`m_valid = true` 不变 |
| 3（公共虚） | `virtual bool createOffscreenContext(int major, int minor, CtRhiError& err, void* nativeDisplay = nullptr) noexcept = 0;` | `src/rhi/gl/ct_gl_platform.h` | 默认值只在基类公共头声明；派生 override 不重复默认实参，避免歧义 |
| 3a（实现 override） | `bool CtGlPlatformWin32::createOffscreenContext(int major, int minor, CtRhiError& err, void* nativeDisplay) noexcept override;` | `src/rhi/gl/win32/ct_gl_platform_win32.h`、`src/rhi/gl/win32/ct_gl_context_win32.cpp` | 函数首部 `(void)nativeDisplay;` 显式忽略；WGL bootstrap / pixel format / core context 路径逐字不变 |
| 3b（实现 override） | `bool CtGlPlatformEgl::createOffscreenContext(int major, int minor, CtRhiError& err, void* nativeDisplay) noexcept override;` | `src/rhi/gl/egl/ct_gl_platform_egl.cpp` | 仅当 `CRISP_RHI_EGL_WAYLAND` 且运行时 `EGL_PLATFORM=wayland` 且 `nativeDisplay != nullptr` 时，把该 `void*` 解释为 `wl_display*` 并传给 `eglGetPlatformDisplayEXT(EGL_PLATFORM_WAYLAND_EXT, nativeDisplay, nullptr)`；否则逐字沿用既有 `initializeDisplay()` |

- **公共头增量完整准确计数（共 6 处，全部源码兼容、既有调用点零改动）**：
  1. `src/ui/ct_input_mapper.h`：`enum class CtKeySourceKind` 增 `kWaylandKeySym = 3`；
  2. `src/rhi/gl/ct_gl_context.h`：`CtGlContext::create(CtGlApi&, CtRhiError&, void* nativeDisplay = nullptr)`；
  3. `src/rhi/gl/ct_render_device_gl.h`：`CtRenderDeviceGl::create(const CtRhiDeviceDesc&, CtRhiError&, void* nativeDisplay = nullptr)`；
  4. `src/rhi/gl/ct_gl_platform.h`：`CtGlPlatform::createOffscreenContext(int, int, CtRhiError&, void* nativeDisplay = nullptr)`；
  5. `src/event/ct_input.h`（W-UI3/D7）：新增 `enum class CtMouseScrollUnit : uint8_t { kPixel = 0, kStep120 = 1 }`；
  6. `src/event/ct_mouse_payload.h`（W-UI3/D7）：新增 `int scrollDeltaX = 0`、`int scrollDeltaY = 0`、`CtMouseScrollUnit scrollUnit = kPixel`（均带默认值，既有聚合初始化调用点零改动）。

  3a/3b 是**实现签名**（派生 override），不计入公共头增量。①②③④ 四处默认参数保证 `CtRenderDeviceGl::create(desc, err)` / `CtGlContext::create(api, err)` / `createOffscreenContext(3, 3, err)` 等**全部既有调用点源码兼容、零改动**；⑤⑥ 是纯增量字段/枚举，不修改任何既有字段。scroll unit 类型放在核心 `crisp::input` 命名空间（而非 `crisp::ui::wayland`），遵循「核心层不依赖平台层」的分层原则。

- **wlDisplay 来源写死**：`CtPlatformWindowWayland` 构造成功后把 `m_nativeHandle.m_display` 作为借用 `wl_display*`，并以成员 `m_display` 保存、经 `nativeDisplay()` getter 暴露；Wayland present 适配层在 GL device 创建之前从窗口取该 getter，传入 `makeFrame(...)` → `CtRenderDeviceGl::create(desc, err, nativeDisplay)`。**display 走构造参数；`CtWaylandBindings` 不含 display**；事件源构造同样用独立 `void* display` 参数。EGL/事件源都不自行 connect 第二份 display。
- 保持 surfaceless-first 默认；wayland display 创建失败则回退原路径并令窗口能力为 false。`chooseConfig()` 按实际选中的 display 决定 surface bit：wayland display 成功才用 `EGL_WINDOW_BIT | EGL_PBUFFER_BIT`，否则维持仅 `EGL_PBUFFER_BIT`，保证 `rhi_gl_tests` 离屏探针零回归。`supportsSurfaces()` 为运行时判定，非编译期 true。
- EGL 表固定容量 4（对齐 RHI6），镜像 `EGLSurface` / native 指针 / magic / `generationSnapshot`（直接复制句柄 POD 的 `m_generation`，不用全局 EGL 计数）。`createSurface()` 经准入→`eglCreateWindowSurface`→`eglQuerySurface` 回填；`destroySurface()` / `swapBuffers()` / `getSurfaceSize()` / `destroyContext()` 语义逐字沿用 docs/ui/13 A-D3。
- CI env 隔离：new present target 设 `EGL_PLATFORM=wayland;LIBGL_ALWAYS_SOFTWARE=1`，其余 target 仍用全局 `EGL_PLATFORM=surfaceless`；`linux-gl` / `linux-gl-present` 保持 X11 配置不变。

### D11：测试设计

- `ui3_wayland_platform_tests`（纯逻辑、无需 compositor，手写 test double，禁 mock 框架）：
  1. mapper 表驱动：含大小写 keysym 归一、`0xff00+` 语义 keysym 保留、`kWaylandKeySym` 的 Tab `0xff09` / F1–F12 `0xffbe…0xffc9` / 方向 `0xff51…0xff54` / Enter/Backspace/Delete/Insert/Home/End/PageUp/PageDown/Escape/Space/CapsLock；双击窗口 `kWaylandDoubleClickGap=500ms` / `kWaylandDoubleClickDistance=4px` 由命名常量锁定并单测覆盖；
  2. time anchor / wrap 边界：`==2^31` 不回绕、`>2^31` 才回绕；锚点固定后断言回绕修正相对朴素换算的时间戳跳变约 `2^32 ms`（不只查 epoch）；断言每次带时间戳事件后 `m_lastPlatformMs == eventMs`（含 `eventMs == 0`）、首事件后 `m_anchored` 恒 true；过滤类型表锁定 `kConfigure/kClose/kKeymap/kRepeatInfo/kOther/kFrame/kEnter/kLeave/kAxisValue120` 不进入锚点（后四者 wire 上无 time 参数）；
  3. repeat 缓存置位/释放、`repeat_info(0,0)` 只消费 compositor 事件；
  4. ring 容量 `CtWaylandMsgRing::kCapacity` 与溢出计数；
  5. xdg-shell 三表内容锁定，**区分“使用到”与“未调用”**：
     - 使用到的 request/event 锁定**真实签名 + opcode**：`xdg_wm_base.create_positioner("n")` / `get_xdg_surface("no")` / `pong("u")` / `ping("u")` / `xdg_surface.configure("u")` / `ack_configure("u")` / `xdg_toplevel.set_title("s")` / `configure("iiia")` / `close("")` 等，并断言 destroy 槽存在且为 destructor；
     - `get_xdg_popup` **永不调用**，只锁“槽数 = 4、opcode = 2、destroy 槽存在性”，**不把任何错误短签名写成权威**；表中写真实 wire 签名 `n?ooouii`（new_id, ?object, object, object, uint, int, int）作为事实记录；测试注释显式说明二者区别：前者 assert signature，后者只 assert 槽位不 assert 调用；
  6. axis 序列三用例：value120 先到、legacy 先到、缺 `axis_stop` 走 1000ms 超时；
  7. 分配计数（`tests/ui/platform/alloc_counter.h/.cpp` 全局 operator new hook，仅此 target 链接）：**只断言回调写 ring + mapper + ring drain 到 payload 入队前的路径**，`CtQueue::push()` 不在范围；
  8. 窗口契约（POD magic/generation 校验、configure→ack→commit 顺序、降级码、`nativeDisplay()` 返回与 `nativeHandle()->m_display` 同值）。

- `dual_run_ui_wayland`：用 `mapWayland*` 产出 core payload 驱动同一 `CtUiDualModel`，**驱动 `docs/ui/09 §2 固定语义序列**（焦点进入 → 按钮单击 → Tab×2 → UI7 控件；无 axis、无双击），日志按 **§2 日志格式** `ui_wayland.log`，`C x y` / `E <len>` / `F <objectId>` / `T <objectId> <state>` 同形，timestamp/text 排除。golden 与 `docs/ui/09 §4` 逐行一致（15 行）：

  ```
  F 4
  C 40 15
  F 4
  F 3
  F 3
  F 4
  C 10 12
  T 7 2
  C 10 12
  T 8 2
  T 9 1
  T 9 2
  T 5 2
  T 6 2
  T 5 0
  ```

- `dual_ui_wayland_compare`（`cmake -P compare_ui_wayland.cmake`，`-DCRISP_UI_QT_ENABLED=${CRISP_UI_QT_HOST_ENABLED}`）：显式 Qt host 开关为 ON 时与 `ui_qt.log` 逐字节比对；为 OFF 时用 `docs/ui/16` D9 所述 golden trace fallback 机制（与 `tests/ui/compare_ui_x11.cmake` 同构：空日志 FATAL、`DEPENDS` 保证顺序、忽略 stale `ui_qt.log`）。

- `rhi_gl_wayland_present_tests`：**复用 `tests/rhi/gl_present_main.cpp`** 作为入口，`SKIP_RETURN_CODE 77` + `headlessSkipped()` 语义不变（probe 无 GL ≥3.3 返回 77；真实失败优先返回 1）；P1–P6 + RHI6 双窗口 + RHI7 sRGB 镜像用例；窗口析构前先 `kit.dev.reset()`。适配层逐函数分支见下表：

| 函数 | 适配层角色 | Wayland 分支（逐函数） |
|---|---|---|
| `createPresentWindow(w, h)` | 创建窗口 + **存 display** | `auto window = std::make_unique<CtPlatformWindowWayland>("rhi_gl_present_test", w, h)`；`isNull()` 为 true 返回 nullptr；`show()`；窗口内部以成员 **`void* m_display`** 保存 `wl_display_connect()` 得到的借用指针（与 `m_nativeHandle.m_display` 同值），通过 getter **`void* nativeDisplay() const noexcept`** 供给 `makeFrame`，通过 **`const CtWaylandWindowHandle* nativeHandle() const noexcept`** 供给 `surfaceHandle()` |
| `surfaceHandle()` | 借用 POD | `h.native = window ? window->nativeHandle() : nullptr`（借用 `CtWaylandWindowHandle*` POD，不复制 wl 对象） |
| `attachWindow()` | **仅用 `surfaceHandle`，无平台分支** | `if (!window) return kSurfaceNotAttached; return dev.attachSurface(surfaceHandle(window));` 与 X11/Win32 完全同形；窗口已创建后 attach 失败是真失败、不转 skip |
| `registerWindow()` | **仅用 `surfaceHandle`，无平台分支** | `if (!window) return kSurfaceNotAttached; return dev.registerSurface(surfaceHandle(window), id);` 与 X11/Win32 完全同形 |
| `presentDesc(w, h)` | 平台无关 | 仅填 `d.api = kOpenGL; d.surfaceSize = {w,h}`，**不携带 display**；display 只经 `makeFrame` 的显式参数进入 device |
| `clientSize()` | client 区权威 | `const CtSize s = window->surfaceSize(); w = s.width; h = s.height;`（对齐 docs/ui/13 §5.4） |
| `resizeWindow()` | 异步 configure | `window->resize(w, h)` 后等待 `xdg_surface.configure`，再 `applyConfigure(serial, width, height)` 完成 ack → `wl_egl_window_resize` → commit；**不**像 X11 用 `XSync`；超时则判环境 skip |
| `destroyWindow()` | 先设备后窗口 | `kit.dev.reset()`（调用方先执行）后再 `window.reset()`；window 内按 D9 析构序 destroy xdg/egl 对象并 disconnect |
| `invalidPresentHandle()` | 坏 POD | `m_magic ^ 0x1`（坏 magic）、`m_surface = nullptr`（空 surface）、`m_generation = 1`、`m_display = reinterpret_cast<void*>(0x1000)`，`h.native = &pod`；先被对齐/低地址校验与 magic 校验拒绝，绝不解引用 |
| `makeFrame(w, h, format, nativeDisplay)` | 设备创建（**新签名**） | `FrameKit makeFrame(int w, int h, CtRhiPixelFormat format = kRgba8Unorm, void* nativeDisplay = nullptr)`：`kit.dev = CtRenderDeviceGl::create(presentDesc(w, h), err, nativeDisplay)`；无窗口 P1/P2 offscreen 用例传 `nullptr`（默认值），逐字保持既有行为 |
| `makeFrameForWindow(window, w, h, format)` | **ForWindow 包装** | `FrameKit makeFrameForWindow(const PresentWindow& window, int w, int h, CtRhiPixelFormat format = kRgba8Unorm)`：内部 `return makeFrame(w, h, format, window ? window->nativeDisplay() : nullptr);`；所有有窗口用例（P3–P6、RHI6、RHI7）改走此包装，**杜绝“本地 void* 存了但到不了 makeFrame”** |
| RHI6 多窗口辅助 | 同 display 约束 | `registerWindow` / `selectSurface` / `unregisterSurface` 共用同一 device；device 级 display 在 create 时固定，第二个及以后窗口必须来自**同一 wl_display**（测试断言各窗口 `nativeDisplay()` 相等）；surface 表容量 4（对齐 `kMaxRhiSurfaces`），重复窗口复用已有 id，`kNoSurfaceId` 为 off-screen 选择而非释放 |

### D12：CI 门禁

- `portable.yml` 新增 `linux-wayland-ui`（headless weston，**不需要 xvfb**）：
  - apt：`libwayland-dev libxkbcommon-dev wayland-protocols libegl1-mesa-dev libgl1-mesa-dev weston`（另含 cmake/ninja/g++）；`mkdir -p -m 700 "$XDG_RUNTIME_DIR"` 并导出，`WAYLAND_DISPLAY=crisp-wayland`，后台起 `weston --backend=headless-backend.so --socket=crisp-wayland`。
  - 配置：`-DCRISP_UI_WAYLAND=ON -DCRISP_UI_X11=OFF -DCRISP_UI_QT_HOST_ENABLED=OFF -DCRISP_RHI_OPENGL=OFF`，不装 `qt6-base-dev`。
  - 注册门禁：`ui3_wayland_platform_tests`、`dual_run_ui_wayland`、`dual_ui_wayland_compare` 在 `build/tests/ui/CTestTestfile.cmake` 中出现；运行门禁：由 `ci/ci_step.sh` 用 `tee` 生成的 `Test.log` 中出现目标名且**同时拒绝 `***Skipped` 与 `***Not Run`**；`--no-tests=error` 拒绝零测试过滤。
  - 失败 dump：`ui_wayland.log`、`ui_qt.log`、`Test.log` tail、weston 日志。
- `portable.yml` 新增 `linux-gl-wayland-present`：配置 `-DCRISP_UI_WAYLAND=ON -DCRISP_UI_X11=OFF -DCRISP_UI_QT_HOST_ENABLED=OFF -DCRISP_RHI_OPENGL=ON`，target `ENVIRONMENT` 设 `EGL_PLATFORM=wayland;LIBGL_ALWAYS_SOFTWARE=1`；入口复用 `tests/rhi/gl_present_main.cpp`，`SKIP_RETURN_CODE 77` + `headlessSkipped()` 不变；注册+非 skip 门禁覆盖 `rhi_gl_tests` 与 `rhi_gl_wayland_present_tests`；失败 dump `Test.log` tail。
- **精确 grep 片段（两个新 job 共用，`bash -eo pipefail` 下执行；日志统一为 `ci/ci_step.sh` 的 `tee` 输出，删除 `build/Testing/Temporary/LastTest.log`）**：

  ```bash
  # 1) registration gate
  grep -F "ui3_wayland_platform_tests" build/tests/ui/CTestTestfile.cmake
  grep -F "dual_run_ui_wayland" build/tests/ui/CTestTestfile.cmake
  grep -F "dual_ui_wayland_compare" build/tests/ui/CTestTestfile.cmake

  # 2) run gate: target present AND neither skipped nor not-run.
  #    LOG is produced by ci_step.sh ("Test" label -> tee Test.log).
  #    NEVER read build/Testing/Temporary/LastTest.log.
  LOG=Test.log
  grep -F "rhi_gl_wayland_present_tests" "$LOG"
  if grep -Eq '\*\*\*Skipped|\*\*\*Not Run' "$LOG"; then
      echo "ERROR: skipped or not-run test detected" >&2
      exit 1
  fi

  # 3) no false green from empty filters (kept for every -R step)
  ctest --test-dir build --output-on-failure --no-tests=error -R wayland
  ```

  UI job 把第 2 段的目标名替换为三个 UI 目标即可；两个 job 都保留 `--no-tests=error`。既有 `linux-gl` / `linux-gl-present` / `linux-ui-native` 的 X11 路径与 env 不变，三者互不替代；其现有 `grep -q '...' Test.log` / `! grep -q '...\*\*\*Skipped' Test.log` 门禁同口径，仅补 `***Not Run` 拒绝即完全对齐。
- 两个 job 均显式 `defaults.run.shell: bash -eo pipefail {0}`。

### D13：闭合事件域与平台插件边界（rev.3 裁定）

- **结论：不冲突，但需要明确边界**。闭合 `CtEventSet<Ts...>` 管的是"域内有哪些强类型载荷、谁拥有分发与 trace schema"；插件化管的是"谁提供把原生事件翻译进该域的实现"。二者位于不同层，前者是宿主编译期契约，后者是源/适配器层的替换点。
- **宿主所有权**：应用/宿主拥有 `CtEventSet`、`CtDispatcher<EventSet>`、`CtQueue<EventSet>`、trace schema 与线程亲和规则。集合在编译期固定；新增载荷必须由宿主扩展 `CtEventSet<Ts..., MyPayload>` 并重新实例化 dispatcher，`std::visit` 穷尽性仍在编译期校验（docs/event-system/05 §3.2 契约 #5）。
- **平台源作为插件**：Win32/X11/Wayland/Qt 桥（含本提案中以 CMake 选项选择的平台实现）实现 `CtEventSource`，只把原生事件翻译成宿主集合内已声明的 `CtEvent<T>`；`CtWaylandEventSource<EventSet>` 因此不得声明自有 EventSet、不得在运行时追加载荷类型、不得跨集合下转型。平台差异通过 `CtPlatformWindow` / `CtEventSource` 接口和构造期注入（`CtWaylandBindings`、`nativeDisplay`）表达。
- **二进制插件的边界**：当前阶段只支持链接期/CMake 选择的平台实现，不做运行时 `dlopen` 式事件类型扩展。若未来必须让二进制插件产生宿主未预知事件，宿主需先在集合内放置通用载荷（如 `CtQtEventPayload` 式 opaque 载荷 + 稳定 type key + 显式 trace/drop 通道），并接受该路径的类型检查从编译期退化为运行时校验；这属于宿主显式决策，不是平台源默认能力。
- **禁止项**：运行时拼接 `std::variant`、插件私改 trace schema、`eventSetId()` 断言后跨集合 `static_cast`、以 `int` 事件码绕过 `CtEventTraits<T>`。Wayland 的 `kWaylandKeySym=3` 只是在既有 `CtKeyPayload` 内新增来源枚举，不改变闭合事件域。

---

## 4. 类与接口清单（精确签名 + 英文 Doxygen 注释，骨架可编译复核）

```cpp
// ---------- src/ui/ct_input_mapper.h — PUBLIC core header change #1 ----------
enum class CtKeySourceKind : std::uint8_t {
    kWin32Vk = 0,      ///< Windows virtual-key code (8-bit)
    kQtKey = 1,        ///< Qt::Key enum value
    kX11KeySym = 2,    ///< X11 KeySym, normalized by the X11 platform mapper
    kWaylandKeySym = 3 ///< xkbcommon keysym, normalized by the Wayland mapper
};
```

```cpp
// ---------- src/ui/platform/ct_time_anchor.h (NO X11/Wayland headers) ----------
namespace crisp::ui::platform {

/// Shared 32-bit platform time anchor. The epoch counts true low-32-bit wraps
/// detected by notePlatformTime(). Owned by the platform event source.
/// X11's former m_serverMs field maps 1:1 onto m_platformMs.
struct CtPlatformTimeAnchor final {
    std::chrono::steady_clock::time_point m_steady{}; ///< steady instant at anchor
    std::uint32_t m_platformMs = 0;   ///< first observed platform timestamp (ms)
    std::uint32_t m_epoch = 0;        ///< number of 2^32 wraps
    std::uint32_t m_lastPlatformMs = 0; ///< last timestamped event; ALWAYS updated
    bool m_anchored = false;          ///< true forever after the first event
};

/// Establish or advance a shared time anchor. A wrap is counted only when
/// eventMs < last and (last - eventMs) > 2^31; equality is NOT a wrap.
/// Every call unconditionally writes m_lastPlatformMs = eventMs (including 0).
/// m_anchored is set on the first call and stays true. Allocation-free; UI thread.
void notePlatformTime(CtPlatformTimeAnchor& anchor,
                      std::uint32_t eventMs) noexcept;

/// Convert a 32-bit platform timestamp to steady_clock. The anchor base does
/// NOT include the epoch: offset = m_steady - ms(m_platformMs);
/// ts = offset + ms(eventMs + m_epoch * 2^32). Allocation-free.
std::chrono::steady_clock::time_point
convertPlatformTime(const CtPlatformTimeAnchor& anchor,
                    std::uint32_t eventMs) noexcept;

/// Test-only anchor injection; avoids a real compositor/server roundtrip.
void setTimeAnchorForTest(CtPlatformTimeAnchor& anchor,
                          std::chrono::steady_clock::time_point steady,
                          std::uint32_t platformMs) noexcept;

} // namespace crisp::ui::platform
```

```cpp
// ---------- PUBLIC header change #2: src/rhi/gl/ct_gl_context.h ----------
class CtGlContext {
public:
    /// Bootstrap the platform context; nativeDisplay is forwarded unchanged to
    /// CtGlPlatform::createOffscreenContext(). Existing 2-arg call sites are
    /// source-compatible (default argument).
    bool create(CtGlApi& api, CtRhiError& err,
                void* nativeDisplay = nullptr) noexcept;
    // ... unchanged members ...
};

// ---------- PUBLIC header change #3: src/rhi/gl/ct_render_device_gl.h ----------
class CtRenderDeviceGl final : public CtRenderDevice {
public:
    /// nativeDisplay is forwarded unchanged to CtGlContext::create(). Existing
    /// 2-arg call sites are source-compatible (default argument).
    static std::unique_ptr<CtRenderDeviceGl> create(
        const CtRhiDeviceDesc& desc, CtRhiError& err,
        void* nativeDisplay = nullptr) noexcept;
    // ... unchanged members ...
};

// ---------- PUBLIC header change #4: src/rhi/gl/ct_gl_platform.h ----------
class CtGlPlatform {
public:
    /// Win32 ignores nativeDisplay; EGL with EGL_PLATFORM=wayland interprets it
    /// as wl_display*. Default argument keeps every caller source-compatible.
    virtual bool createOffscreenContext(int major, int minor, CtRhiError& err,
                                        void* nativeDisplay = nullptr) noexcept = 0;
    // ... unchanged members ...
};

// ---------- IMPLEMENTATION overrides (NOT public header increments) ----------
// src/rhi/gl/win32/ct_gl_platform_win32.h / ct_gl_context_win32.cpp
bool CtGlPlatformWin32::createOffscreenContext(
    int major, int minor, CtRhiError& err,
    void* nativeDisplay) noexcept override;      // (void)nativeDisplay; WGL unchanged

// src/rhi/gl/egl/ct_gl_platform_egl.cpp
bool CtGlPlatformEgl::createOffscreenContext(
    int major, int minor, CtRhiError& err,
    void* nativeDisplay) noexcept override;      // EGL wayland branch consumes it
```

```cpp
// ---------- tests/rhi/test_rhi_gl_present.cpp — adapter signatures ----------
FrameKit makeFrame(int w, int h,
                   CtRhiPixelFormat format = CtRhiPixelFormat::kRgba8Unorm,
                   void* nativeDisplay = nullptr) noexcept;

FrameKit makeFrameForWindow(const PresentWindow& window, int w, int h,
                            CtRhiPixelFormat format =
                                CtRhiPixelFormat::kRgba8Unorm) noexcept;
// makeFrameForWindow = makeFrame(w, h, format, window ? window->nativeDisplay() : nullptr)

// CtPlatformWindowWayland getters used by the adapter:
//   void* nativeDisplay() const noexcept;                      // borrowed wl_display*
//   const crisp::platform::CtWaylandWindowHandle* nativeHandle() const noexcept;
```

```cpp
// ---------- src/ui/platform/wayland/ct_wayland_types.h ----------
#include <chrono>
#include <cstddef>
#include <cstdint>

namespace crisp::ui::wayland {

using CtWaylandTimeAnchor = crisp::ui::platform::CtPlatformTimeAnchor;

/// Normalized Wayland message kinds. No libwayland type is exposed.
enum class CtWaylandMsgType : std::uint8_t {
    kKeyPress = 0, kKeyRelease = 1,
    kButtonPress = 2, kButtonRelease = 3, kMotion = 4,
    kAxis = 5, kAxisValue120 = 6, kAxisStop = 7,
    kFrame = 8,                       ///< wl_pointer.frame (axis boundary)
    kConfigure = 9, kClose = 10, kKeymap = 11, kRepeatInfo = 12,
    kEnter = 13, kLeave = 14, kOther = 255,
};

/// Origin of a wl_pointer axis sequence (v5+).
enum class CtWaylandAxisSource : std::uint8_t {
    kUnknown = 0, kWheel = 1, kFinger = 2,
};

/// Unit carried by CtMousePayload after axis normalization. Defined in the
/// CORE header src/event/ct_input.h (namespace crisp::input) so the payload
/// never depends on the platform layer; see D7 and D10 item 5.
/// enum class CtMouseScrollUnit : std::uint8_t { kPixel = 0, kStep120 = 1 };

/// Per-axis state of one bounded axis sequence (frame/axis_stop delimited).
struct CtWaylandAxisStep final {
    bool m_legacySeen = false;   ///< legacy axis observed in this sequence
    bool m_value120Seen = false; ///< axis_value120 observed in this sequence
    std::chrono::steady_clock::time_point m_lastTime{}; ///< for 1000ms bound
};

/// Whole pointer axis sequence; index 0 = horizontal, 1 = vertical.
struct CtWaylandAxisSequence final {
    CtWaylandAxisStep m_axes[2]{};
    bool m_frameBoundary = false; ///< an outstanding frame/axis_stop was seen
    std::chrono::steady_clock::time_point m_started{};
};

/// Borrowed object bundle supplied by the owning window before callbacks are
/// registered. Every pointer is BORROWED; the window outlives the source.
/// NOTE: the wl_display* is NOT part of this bundle; it is passed as a separate
/// constructor argument to CtWaylandEventSource.
struct CtWaylandBindings final {
    void* m_seat = nullptr;        ///< borrowed wl_seat*
    void* m_pointer = nullptr;     ///< borrowed wl_pointer*
    void* m_keyboard = nullptr;    ///< borrowed wl_keyboard*
    void* m_xdgSurface = nullptr;  ///< borrowed xdg_surface*
    void* m_xdgToplevel = nullptr; ///< borrowed xdg_toplevel*
};

/// Owned connection result of connectWayland(). The display pointer and the
/// bound globals are released by disconnectWayland(). W-UI2 adopts this
/// object into CtPlatformWindowWayland; no second wl_display_connect().
struct CtWaylandConnection final {
    void* m_display = nullptr;      ///< owned wl_display*
    void* m_compositor = nullptr;   ///< owned wl_compositor*
    void* m_seat = nullptr;         ///< owned wl_seat*
};

/// Connect to the default compositor and bind the core globals through the
/// wl_registry listener. Setup path only; the roundtrip may block.
bool connectWayland(CtWaylandConnection* out) noexcept;

/// Destroy bound globals and disconnect the display. Safe on partial input.
void disconnectWayland(CtWaylandConnection& connection) noexcept;

/// Pure value-semantic message carrier written by libwayland callbacks.
/// All fixed-point values are converted to integers in the native TU.
struct CtWaylandMsg final {
    CtWaylandMsgType type = CtWaylandMsgType::kOther;
    std::uint32_t time = 0;      ///< compositor 32-bit milliseconds
    int x = 0;
    int y = 0;
    std::uint32_t state = 0;     ///< raw pointer/button state mask
    std::uint32_t keySym = 0;    ///< normalized xkbcommon keysym
    std::uint32_t keyCode = 0;   ///< evdev keycode
    std::uint32_t button = 0;    ///< Linux input-event button code
    std::int32_t axisValue = 0;  ///< legacy wl_fixed_t converted to int
    std::int32_t axisValue120 = 0;
    CtWaylandAxisSource axisSource = CtWaylandAxisSource::kUnknown;
    std::uint8_t axis = 0;       ///< 0 = horizontal, 1 = vertical
    std::uint32_t serial = 0;    ///< xdg/wl serial for ack_configure
    bool isSelfRepeat = false;   ///< source-timer repeat (D6); not from wire
};

/// Fixed-capacity ring written by callbacks and drained by poll().
/// Overflow increments m_dropped; it never grows or allocates.
struct CtWaylandMsgRing final {
    static constexpr std::size_t kCapacity = 256;
    void push(const CtWaylandMsg& msg) noexcept;
    bool pop(CtWaylandMsg* out) noexcept;
    void clear() noexcept;
    CtWaylandMsg m_ring[kCapacity]{};
    std::size_t m_head = 0;
    std::size_t m_tail = 0;
    std::size_t m_dropped = 0;
};

} // namespace crisp::ui::wayland
```

```cpp
// ---------- src/ui/platform/wayland/ct_wayland_mapper.h ----------
// FREE FUNCTIONS ONLY; no class CtWaylandMapper exists.
namespace crisp::ui::wayland {

/// Normalize an xkbcommon keysym: 'a'-'z' -> 'A'-'Z', other ASCII 0x20-0x7E
/// unchanged, semantic keysyms >= 0xff00 preserved; everything else is 0.
/// Portable TU; no libwayland/xkbcommon header; zero allocation.
std::uint32_t normalizeWaylandKeySym(std::uint32_t keySym) noexcept;

/// Map a Wayland mouse message into a CRISP input payload. `heldButtons`
/// is the strong-typed mask maintained by the event source.
crisp::ui::platform::CtInputMapperResult
mapWaylandMouse(const CtWaylandMsg& msg, const CtSize& widgetSize,
                crisp::ui::platform::CtDblClickState& dblClick,
                const crisp::ui::platform::CtPlatformTimeAnchor& anchor,
                crisp::input::CtMouseButtons heldButtons) noexcept;

/// Map a Wayland key message. `rawModifiers` comes from the effective xkb
/// modifier state; consumed modifiers are NOT part of the payload.
crisp::ui::platform::CtInputMapperResult
mapWaylandKey(const CtWaylandMsg& msg, bool isAutoRepeat,
              crisp::input::CtModifiers rawModifiers) noexcept;

} // namespace crisp::ui::wayland
```

```cpp
// ---------- src/platform/ct_wayland_window_handle.h ----------
namespace crisp::platform {

constexpr std::uint64_t kWaylandWindowHandleMagic = 0x43525759314E4421ULL;

/// Borrowed native-window identity shared by the Wayland UI platform and the
/// EGL window-present backend. Owned by CtPlatformWindowWayland; consumers
/// must not free, mutate, or keep the pointer after window destruction.
struct CtWaylandWindowHandle final {
    std::uint64_t m_magic = kWaylandWindowHandleMagic;
    std::uint64_t m_generation = 0; ///< process-wide atomic; detects address reuse
    void* m_display = nullptr;      ///< borrowed wl_display*
    void* m_surface = nullptr;      ///< borrowed wl_surface*
    void* m_eglWindow = nullptr;    ///< borrowed wl_egl_window*, lazily created
};

/// Validate a borrowed handle before any dereference. Pseudo handles such
/// as 0x1 or 0x1234 are rejected before reading m_magic.
bool isValidWaylandWindowHandle(const void* handle) noexcept;

} // namespace crisp::platform
```

```cpp
// ---------- src/ui/platform/wayland/ct_wayland_event_source.h ----------
namespace crisp::ui {

/// Wayland polling source. wl_display/seat objects are BORROWED: the owning
/// CtPlatformWindowWayland deactivates + detaches this source before destroy.
/// All libwayland callbacks run on the UI thread and only fill the ring.
/// The display is passed as its OWN constructor argument; CtWaylandBindings
/// deliberately has no display member.
template <typename EventSet>
class CtWaylandEventSource final : public crisp::event::CtEventSource {
public:
    CtWaylandEventSource(void* display,
                         const wayland::CtWaylandBindings& bindings) noexcept;

    void poll(crisp::event::CtQueueBase& queue) override;
    bool activate() override;
    void deactivate() noexcept override;
    std::string_view sourceName() const noexcept override;
    bool needsPollingWakeup() const noexcept override { return true; }

    /// True after xdg_toplevel.close was observed (X11 closeRequested analog).
    bool closeRequested() const noexcept { return m_closeRequested; }

    /// True after xdg_toplevel.configure reported the activated state.
    bool isActive() const noexcept { return m_activated; }

    /// Test-only hooks: deterministic anchor, repeat, injection, counters.
    void setTimeAnchorForTest(std::chrono::steady_clock::time_point steady,
                              std::uint32_t platformMs) noexcept;
    std::uint32_t epochForTest() const noexcept; ///< observed wrap count
    std::uint32_t lastPlatformMsForTest() const noexcept; ///< D5 write-back
    bool computeAutoRepeatForTest(std::uint32_t keySym, bool pressed) noexcept;
    void injectMessageForTest(crisp::event::CtQueueBase& queue,
                              const wayland::CtWaylandMsg& msg,
                              const CtSize& size);
    std::size_t ringDroppedForTest() const noexcept;
    std::size_t activationDroppedForTest() const noexcept;

private:
    static constexpr std::size_t kPendingCapacity = 8;
    static constexpr std::size_t kPressedCapacity = 32;
    static constexpr std::size_t kRepeatCapacity = 32;
    static constexpr std::chrono::milliseconds kAxisSequenceTimeout{1000};

    bool computeAutoRepeat(std::uint32_t keySym, bool pressed) noexcept;
    void advanceAxisSequence(const wayland::CtWaylandMsg& msg) noexcept;
    void handleMessage(crisp::event::CtQueueBase& queue,
                       const wayland::CtWaylandMsg& msg,
                       const CtSize& widgetSize);
    void pumpDisplay() noexcept; // flush + get_fd + poll(0) + dispatch_pending

    void* m_display = nullptr;                         // borrowed, ctor arg
    wayland::CtWaylandBindings m_bindings{};           // NO display member
    bool m_active = false;
    bool m_closeRequested = false;
    bool m_activated = false;
    wayland::CtWaylandMsgRing m_ring{};
    wayland::CtWaylandMsg m_pending[kPendingCapacity]{};
    std::size_t m_pendingCount = 0;
    std::uint32_t m_pressedKeys[kPressedCapacity]{};
    std::size_t m_pressedCount = 0;
    wayland::CtWaylandAxisSequence m_axisSequence{};
    crisp::ui::platform::CtPlatformTimeAnchor m_anchor{};
    int m_width = 0;
    int m_height = 0;
    std::size_t m_activationDropped = 0;
};

} // namespace crisp::ui
```

```cpp
// ---------- src/ui/platform/wayland/ct_platform_window_wayland.h ----------
namespace crisp::ui {

/// Wayland window owner. The source borrows wl_display/wl_surface;
/// destruction order is deactivate -> detach -> send xdg destroy requests ->
/// wl_surface_destroy -> wl_display_disconnect.
class CtPlatformWindowWayland final : public CtPlatformWindow {
public:
    CtPlatformWindowWayland(const char* title, int width, int height);
    ~CtPlatformWindowWayland() override;

    CtPlatformWindowWayland(const CtPlatformWindowWayland&) = delete;
    CtPlatformWindowWayland& operator=(const CtPlatformWindowWayland&) = delete;

    CtSize surfaceSize() const noexcept override;
    void show() override;
    void hide() noexcept override;
    std::shared_ptr<crisp::event::CtEventSource> eventSource() override;

    /// True when connect/bind/create failed; callers must check first.
    bool isNull() const noexcept;

    /// True after xdg_toplevel.close was observed.
    bool closeRequested() const noexcept;

    /// True after xdg_toplevel.configure reported the activated state.
    bool isActive() const noexcept;

    /// Borrowed wl_display* for the GL device creation path. Stored in m_display
    /// by construction; makeFrameForWindow() reads it through this getter.
    void* nativeDisplay() const noexcept;

    /// Borrowed handle for the EGL backend; owned by this window.
    /// m_display is the same wl_display* injected before GL device creation.
    const crisp::platform::CtWaylandWindowHandle* nativeHandle() const noexcept;

    /// Resize request; configure -> ack_configure -> egl resize -> commit.
    void resize(int width, int height) noexcept;

    /// Apply a pending configure: ack_configure -> resize egl window -> commit.
    void applyConfigure(std::uint32_t serial, int width, int height) noexcept;

private:
    void* m_display = nullptr;   ///< borrowed wl_display*; exposed by nativeDisplay()
    void* m_surface = nullptr;
    void* m_xdgSurface = nullptr;
    void* m_xdgToplevel = nullptr;
    int m_width = 0;
    int m_height = 0;
    bool m_closeRequested = false;
    bool m_activated = false;
    crisp::platform::CtWaylandWindowHandle m_nativeHandle{};
    std::shared_ptr<CtWaylandEventSource<CtUiEventSet>> m_eventSource;
};

} // namespace crisp::ui
```

---

## 5. 事件/时间/输入映射模型

**事件流水线（固定顺序）**：libwayland callback → `CtWaylandMsgRing::push()`（`kCapacity = 256`，满则 `m_dropped++`）→ `CtEventLoop` 16ms 定时唤醒 → `poll()` 断言 EventSet → 回放激活缓存 → `pumpDisplay()` → 排空 ring → 按 D5 过滤条件调用 `notePlatformTime()`（`m_lastPlatformMs = eventMs` 每次必写，`m_anchored` 建锚后恒 true）→ `advanceAxisSequence()` / `mapWaylandKey/mapWaylandMouse` → `CtInputMapperResult` → `std::visit` → `CtQueue<EventSet>::push<T>(broadcast, CtEvent<T>(kSystem, payload))`。零分配断言只覆盖到 payload 构造完成、`push()` 之前。

**时间**：过滤排除 `kConfigure/kClose/kKeymap/kRepeatInfo/kOther`（逐字对齐 `ct_x11_event_source.inl:107-119` 的 `kConfigureNotify/kDeleteRequest/kOther`）；其余事件（含 `time==0`）进入 `notePlatformTime()`：首事件建锚、此后仅当 `eventMs < m_lastPlatformMs && (m_lastPlatformMs - eventMs) > 0x8000'0000u` 递增 epoch（严格大于，等于不回绕），并**无条件写回 `m_lastPlatformMs = eventMs`**。`convertPlatformTime()` 使用固定锚点 `offset = m_steady - milliseconds(m_platformMs)`，`ts = offset + milliseconds(eventMs + m_epoch·2^32)`；回绕修正相对朴素换算跳变约 `2^32 ms`，该跳变量由单测锁定。X11 与 Wayland 共用同一函数，X11 字段 `m_serverMs` 已并入 `m_platformMs`，来源仍是 `PropertyNotify.time`。

**按键归一化**：`xkb_state_key_get_one_sym()` → `normalizeWaylandKeySym()`（a–z→A–Z，其他 ASCII 原样，`0xff00+` 语义 keysym 原样保留）→ `mapKeyToCt(kWaylandKeySym, normalized)` → `CtKeyButton`；`kUnknown` 计数丢弃。raw mods 进 payload，consumed mods 仅 trace。`isAutoRepeat` 由 pressed 集合与 `repeat_info` 定时共同决定；compositor 二次 press 直接 `mapWaylandKey(msg, true, …)` 且不重开定时器。

**鼠标**：button code → `CtMouseButtons` 位；坐标 `wl_fixed_to_int` 后为 widget-local；axis v5 用像素增量，v8 per-axis “先到者胜”对称抑制另一路，`frame`/`axis_stop`/1000ms 超时结束序列，`axis_source` 区分 wheel/finger。

---

## 6. 所有权与线程规则

| 对象 | 所有者 | 借用者 | 规则 |
|------|--------|--------|------|
| `wl_display*` | `CtPlatformWindowWayland`（成员 `m_display` / `m_nativeHandle.m_display`） | event source（**构造参数 `void* display`**）/ EGL（经注入的 `nativeDisplay`） | 窗口析构最后 disconnect；EGL 不自行 connect；`CtWaylandBindings` 不含 display |
| `wl_compositor/wl_seat/xdg_wm_base` | 窗口 | event source（监听器、`CtWaylandBindings`） | 先发 destroy request 再本地释放 |
| `wl_surface` / xdg 对象 | 窗口 | EGL | 窗口必须活到 surface 注销之后 |
| `wl_egl_window*` | 窗口（懒创建） | EGL | 设备析构前 destroy |
| `CtWaylandWindowHandle` | 窗口（值成员） | EGL 只读 | borrowed，generation 快照 |
| `CtWaylandEventSource` | `CtEventLoop`（shared_ptr） | 窗口持有引用 | 窗口 dtor 先 `deactivate()` 再 `CtEventLoop::current()->detachSource(source)`（shared_ptr 值参，逐字同 docs/ui/16 D2） |

所有回调只在 UI 线程 `wl_display_dispatch*()` 内同步触发；不跨线程投递，不使用全局可变状态；`setAffinityThread()` 由 `attachSource()` 设置。EGL 表项只镜像对象绑定，generation 直接复制 POD，避免一个窗口重建使其它项失效。

---

## 7. 热路径零分配与可观测性

- **断言范围（rev.1 收窄，不回退）**：回调写 `CtWaylandMsgRing` → `mapWaylandMouse/mapWaylandKey` → `poll()` 排空 ring 并构造 payload，这一段无 `new` / `std::string` / 动态容器：ring 容量 `CtWaylandMsgRing::kCapacity`、pending 8、pressed/repeat 各 32、mapper variant 值语义；`activate()` 期额外事件进固定缓存。**活跃 `CtQueue::push()`（`std::deque` 首次插入分配）不在零分配断言范围**，与 docs/ui/16 同口径。
- `tests/ui/platform/alloc_counter.h/.cpp` 的全局 `operator new/delete` hook 仅链接到 `ui3_wayland_platform_tests`，断言上述区间 `g_allocCount` 不增；断言在 `push()` 调用前读取计数。
- 观测通道：`sourceName()` 返回 `"CtWaylandEventSource"`；`recordAsyncDrop()` 覆盖 unknown key / 激活丢弃 / ring 溢出；测试钩子暴露 `ringDroppedForTest()` / `activationDroppedForTest()` / `epochForTest()` / `lastPlatformMsForTest()`；v5/v8 axis 对称抑制与 xdg 表 opcode 锁定写 trace。双跑日志只比较 `C x y` / `E <len>` / `F <objectId>`（`docs/ui/09 §2` 日志格式），timestamp/text 排除；固定语义序列权威为 `docs/ui/09 §2`。

---

## 8. 测试与 CI 门禁

| 目标 | 内容 |
|------|------|
| `ui3_wayland_platform_tests` | 纯逻辑：mapper/keysym 归一（含 Tab/F 键/方向键）、anchor/wrap 约 `2^32 ms` 跳变与 D5 写回/过滤、repeat 与 `repeat_info(0,0)`、ring 容量/溢出、xdg 三表锁定（使用到锁真实签名 / 未调用 `get_xdg_popup` 只锁槽位）、axis 三序列、限定范围 alloc counter、POD 与窗口契约 |
| `dual_run_ui_wayland` | 同一 `CtUiDualModel` 产出 `ui_wayland.log`，驱动 `docs/ui/09 §2` 完整固定语义序列（焦点→单击→Tab×2→UI7 控件、无 axis、无双击），按 §4 日志格式与 15 行 golden 记录 |
| `dual_ui_wayland_compare` | `-DCRISP_UI_QT_ENABLED=${CRISP_UI_QT_HOST_ENABLED}`；Qt 日志逐字节或 golden fallback（docs/ui/16 D9 + `compare_ui_x11.cmake` 同构）；空日志 FATAL |
| `rhi_gl_wayland_present_tests` | 复用 `gl_present_main.cpp` / `SKIP_RETURN_CODE 77` / `headlessSkipped()`；P1–P6 + RHI6/RHI7 镜像用例，`EGL_PLATFORM=wayland` env 隔离；`makeFrameForWindow()` 注入 display |

两个新 job（`linux-wayland-ui`、`linux-gl-wayland-present`）均：显式 `bash -eo pipefail {0}`；配置后 grep 注册；ctest 后按 D12 精确片段 grep `Test.log`（由 `ci_step.sh` 的 `tee` 生成，**不再读 `build/Testing/Temporary/LastTest.log`**）目标存在且既非 `***Skipped` 也非 `***Not Run`；`--no-tests=error` 保留；失败 dump `Test.log` 与 dual 日志。既有 job 全部显式 `CRISP_UI_WAYLAND=OFF` 与表中 `CRISP_UI_QT_HOST_ENABLED` 值，`linux-gl` / `linux-gl-present` 的 surfaceless/X11 env 与注册集合不变。

---

## 9. 分阶段实施步骤 W-UI0–W-UI5

| 阶段 | 交付物 | 门禁 |
|------|--------|------|
| W-UI0 | 本架构规范审查至 PASS；开放问题闭合或有决议 | `ARCH_REVIEW_PASS` |
| W-UI1 | `src/ui/platform/ct_time_anchor.*` + X11 等价迁移（`m_serverMs → m_platformMs`，可回退子步骤；`m_lastPlatformMs = eventMs` 每次必写、过滤规则对齐 inl:107-119）；registry/connection/mapper；`kWaylandKeySym=3`；**`src/ui/ct_input_mapper.cpp` 核心 TU 增加 `case CtKeySourceKind::kWaylandKeySym:` 完整表（Tab `0xff09`、F1–F12 `0xffbe…0xffc9`、方向 `0xff51…0xff54`、Enter/Backspace/Delete/Insert/Home/End/PageUp/PageDown/Escape/Space/CapsLock）**；`normalizeWaylandKeySym()` 保留 `0xff00+` | X11 既有测试字节等价；anchor/wrap `2^32 ms` 跳变与写回单测通过；mapper 表驱动含 Tab 通过 |
| W-UI2 | 窗口/surface/xdg/EGL handle；display 走构造参数、`CtWaylandBindings` 不含 display；`m_display` 字段 + `nativeDisplay()` getter；懒创建 `wl_egl_window`；降级码；xdg 三表完整槽（含 `get_xdg_popup` 真实 `n?ooouii`）+ destroy 语义 | 窗口契约 + POD 校验单测；伪句柄拒绝；xdg 表 opcode 锁定单测通过 |
| W-UI3 | event source/输入/activation/drop trace/ring `kCapacity`/对称 axis 抑制/auto-repeat 与 compositor 重复语义 | `ui3_wayland_platform_tests` 全绿；限定范围零分配断言通过 |
| W-UI4 | `dual_run_ui_wayland`（`docs/ui/09 §2` 完整固定序列含 Tab×2、UI7 控件、无 axis）+ `dual_ui_wayland_compare` + `linux-wayland-ui` job | 注册/非 skip/非 not-run 门禁全过；日志与 `docs/ui/09 §4` 15 行 golden 一致 |
| W-UI5 | `linux-gl-wayland-present` job + EGL present（显式 `nativeDisplay` 全链注入 + `makeFrameForWindow`）+ 文档回写 | 审计/审查 PASS；本地 21/21 + Quality/CI #94 全绿；`linux-wayland-ui` 绿；`linux-gl-wayland-present` 按用户决定跳过 Linux 平台验证（待 `crisp-wayland-gbm` self-hosted runner，见 `ci/wayland-egl-setup.md`）；带豁免改 `DEPLOYED_OK` |

---

## 10. 风险与开放问题

| 编号 | 问题 | 建议处置 |
|------|------|----------|
| OQ1 | 是否改用 `wayland-scanner` 生成 xdg-shell | 默认拒绝（AGENTS 原则 6：无构建期代码生成）；仅作为需要修改原则的独立提案，若采纳必须单独评审并更新 D3 完整槽表（含 `get_xdg_popup` 真实签名）。UI6 构建期生成已撤销，不构成先例 |
| OQ2 | compositor 时间是否等于 `CLOCK_MONOTONIC` | 默认首事件建锚；单调快路径需 weston/真实 compositor 实测后再定 |
| OQ3 | axis v5/v8 同序列双计 | 默认 per-axis “先到者胜”对称抑制 + frame/axis_stop/1000ms 定界；需用真实滚轮事件验证 |
| OQ4 | 客户端主动 activation | 最小握手不含 `xdg_activation_v1`；当前仅观察 configure activated state |
| OQ5 | `wl_keyboard.repeat_info(0,0)` | 视为禁用自研 repeat；只消费 compositor 重复事件并按 `isAutoRepeat=true` 映射，不启动定时器 |
| OQ6 | `EGL_PLATFORM_WAYLAND_EXT` 扩展缺失 | 回退 surfaceless 并令 `supportsSurfaces()` false，不 FATAL |
| OQ7 | generation 计数溢出 | 64-bit atomic，实际不可达；文档标注不变量 |
| OQ8 | X11 helper 迁移回归范围 | W-UI1 独立子步骤，失败即回退，不阻塞 Wayland 后续 |
| OQ9 | weston headless 在 CI 的 socket 权限 | job 内 `XDG_RUNTIME_DIR` 700，失败 dump weston 日志 |
| OQ10 | 无 Qt 时 golden trace 与新增 axis 序列差异 | **固定序列驱动 `docs/ui/09 §2` 全部步骤（焦点进入 → 单击 → Tab×2 → UI7 控件），不含 axis、不含双击**；golden 为 §4 的 15 行（`F 4 / C 40 15 / F 4 / F 3 / F 3 / F 4 / C 10 12 / T 7 2 / C 10 12 / T 8 2 / T 9 1 / T 9 2 / T 5 2 / T 6 2 / T 5 0`），与 §4 逐行一致；fallback 机制按 docs/ui/16 D9 + `tests/ui/compare_ui_x11.cmake`，不引用 §6 |

---

## 11. 验收标准 V1–V11（可机械检查）

| ID | 判据 |
|----|------|
| V1 | `grep -rn -E '#include[[:space:]]*[<\"](wayland-client\.h|wayland-egl\.h|xkbcommon/)' src/ui src/platform --include='*.h' --exclude-dir=wayland` 为空；匹配的是 include 指令而非注释词（公共头注释允许出现 `xkbcommon`）；Wayland 头仅出现在 D2 白名单 `.cpp` |
| V2 | Win32 本地全量 ctest **18/18** 无回归；`gpu-d3d11` / `gpu-opengl` 无回归；公共头 4 处增量（枚举 + 三默认参数）不改旧调用；派生 override 只改实现签名 |
| V3 | `linux-wayland-ui` 与 `linux-gl-wayland-present` 两个新 job 全绿；三个 UI 目标与两个 present 目标注册且既非 `***Skipped` 也非 `***Not Run`；门禁只读 `Test.log`，无 `LastTest.log` 引用 |
| V4 | 三个平台 job（X11 `linux-ui-native` / Wayland `linux-wayland-ui` / Qt `linux-headless`）各注册各自目标，互不替代：X11 job 不注册 Wayland 目标，Wayland job 不注册 X11 目标；显式开关值与 D1 表一致 |
| V5 | `CRISP_UI_WAYLAND=OFF` 的 `linux-gl` / `linux-gl-present` 行为逐字不变；`rhi_gl_present_tests` 仅在 X11 present job 注册；裸 `Qt6_FOUND` 不再触发 FATAL；显式 `ON` 与**生效的 UNIX** `WAYLAND/X11=ON` 同开必 FATAL；Windows Win32 + Qt host 继续共存 |
| V6 | `dual_ui_wayland_compare` 通过（显式 `CRISP_UI_QT_HOST_ENABLED` 控制的逐字节比对或 golden fallback）；空日志 FATAL；Tab×2 序列与 `docs/ui/09 §2/§4` 同形 |
| V7 | 代码审计无 `[MUST]`、架构审查 PASS、代码审查 PASS；无错误 annotation；xdg 三表 opcode 数量与 destroy 槽被单测锁定，`get_xdg_popup` 不把错误签名写成权威 |
| V8 | 全部 job 无 `***Skipped` / `***Not Run` 误绿、无 `--no-tests=error` 假绿；零分配断言仅限 ring→mapper→drain-to-payload 区间；D5 写回与过滤规则被单测锁定；历史审查结尾标记 `ARCH_PROPOSED_READY_FOR_REVIEW` / `READY_FOR_REVIEW` / `W_UI1_IMPLEMENTED_READY_FOR_W_UI2` 保留，当前阶段以头部 `W_UI4_IMPLEMENTED_READY_FOR_W_UI5` 为准 |
| V9 | 根 `README.md`、`docs/status.md`、`docs/ui/README.md`、`docs/threading/README.md`、`docs/ui/16` 与本文 §0 均不再以"替代 Qt"为目标，统一为"对标/参考/基线"；内部长期动机只保留在 `AGENTS.md` 与内部重写提案 |
| V10 | CRISP 自身 CMake/源码（排除 `qt-hello/`、`qtbase-everywhere-src-6.2.4/` 等 vendored/示例目录）中无活跃构建期 C++ 生成：在 `CMakeLists.txt`、`src/`、`tests/`、`tools/`、`cmake/` 上 grep `^[[:space:]]*(add_custom_command|qt_wrap_cpp)`、`AUTOMOC[[:space:]]+ON`、`wayland-scanner`、活跃 `Q_OBJECT` 均为空；UI6 golden 头是已提交普通源码并由真实 `.ui` 字节一致性测试锁定；`configure_file` 仅生成 `CTestCustom.cmake`，不生成 C++ |
| V11 | D13 与 `docs/event-system/05` §3.2 契约 #5 明确"域内闭合、源层可插拔"；平台源不得新增 EventSet 类型、不得跨集合下转型或运行时拼 variant |

---

## 12. 文档同步清单

- 替换本文件（17）为 **rev.3**，并在 `docs/ui/README.md` 文档系列表同步第 17 行索引（标注 rev.3 与三项总体修正）。
- `AGENTS.md` 原则 6 改为"无构建期代码生成"；`docs/ui/10-ui6-architecture.md` 与 `tools/ui6_builder` 撤销 `add_custom_command` 生成头，golden 头作为已提交普通源码 + 字节一致性测试。
- `docs/event-system/05-qt-bridge.md` §3.2 契约 #5 记录闭合事件域与平台/插件边界；本文 D13 引用该裁定。
- `docs/ui/06-ui3-architecture.md` 追加「Wayland 原生平台实现」交叉引用，不改写 D1–D12。
- `docs/ui/09-ui3-o4-dual-run.md` 追加 `dual_run_ui_wayland` / golden fallback 说明，明确引用 **§2 固定语义序列 + §4 日志格式/golden**，不写 §6。
- `docs/ui/13-rhi5-window-presentation.md` 追加「A 方向 Wayland present」交叉引用，不改写 §16–17；补记三处默认参数与 `makeFrameForWindow` 的 display 注入链。
- `docs/ui/16-native-ui-platform-layer.md` 追加「A 方向承接 X11」交叉引用，保持 `DEPLOYED_OK` 与 rev.3 历史表述；时间锚点字段改名与 `m_lastPlatformMs` 写回/过滤语义说明指向本文 D5；fallback 权威仍为本文引用的 docs/ui/16 D9 + `tests/ui/compare_ui_x11.cmake`。
- `docs/portability/01` D7 保持 P1 不变量并追加交叉引用；`docs/portability/02` 追加 Wayland EGL 分支与显式 `nativeDisplay` 构造参数注入链说明。
- `docs/status.md` 与 `docs/ui/README.md` 同步 W-UI5 `DEPLOYED_OK`（含 Linux 平台验证豁免说明）；根目录 `README.md` 无 W-UI 状态行，无需改动。

---

ARCH_PROPOSED_READY_FOR_REVIEW
READY_FOR_REVIEW
W_UI1_IMPLEMENTED_READY_FOR_W_UI2
