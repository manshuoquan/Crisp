# UI7-MVP 基础控件补齐（crisp::ui）架构规范

> 版本：**rev.2**（rev.1 架构审查 REJECT → rev.2 完整修订；已按 rev.2 编码）
> 状态：`DEPLOYED_OK`；本地审计/审查/测试闭环完成，`4756c81` 上 CI 13/13 全绿（CI/Portable/Quality #49）。
> 权威前置：`AGENTS.md` 六原则；`docs/style-guide.md`；`docs/ui/03-rewrite-proposal.md` §1.2/§4.4/§4.5；`docs/ui/07-ui4-architecture.md` §3；`docs/ui/08-ui5-architecture.md` §5；`docs/ui/10-ui6-architecture.md` §1/§2/§3；`docs/ui/09-ui3-o4-dual-run.md` §2 固定语义序列 + §4 日志格式/golden。
> 基线：UI1–UI6、O4、RHI1–RHI7、B-UI、A Linux GL present、W-UI1 均已 `DEPLOYED_OK` 或等效闭合。本提案**只做核心控件层增量**，不改写历史裁决，不引入平台依赖。
> 口径：对齐 Qt Widgets 的**常用行为语义与 API 形状**，不追求源码级 API 兼容，不改变对外“对标/参考”表述。

### rev.1 → rev.2 闭合表（架构审查 REJECT 逐条闭合）

| 项 | rev.1 问题 | rev.2 闭合位置 |
|----|------------|----------------|
| P1 | DSL 生成的 `CtButtonGroup` 只是 build 函数局部变量，返回后 radio 的 group weak_ptr 立即过期 | D7：生成结构显式强持有 `group_<name>` 成员，build 函数先创建 group，再传给 radio；golden 头同步 |
| P2 | `git diff --cached --check` 报 4 处行尾空格 | 全文去除 Markdown 硬换行尾随空格 |
| P2 | 三态 checkbox 的 `toggled` 与 `setTristate(false)` 语义不确定 | D2：完整状态×事件表，明确 Checked↔Partial 会发 toggled，partial→unchecked 由 `setTristate(false)` 定案 |
| P2 | DSL 解析器/AST/emitter 改动未落定，`group="name"` 与字符串 token 冲突 | D7：改为 `group=ident`，明确 lexer/parser/AST/emitter/golden 契约 |
| P2 | `CtButtonGroup` 线程契约缺失 | D5：嵌入 `CtThreadAffinity`，`add/remove/notifyChecked/setGroup` 线程规则写明 |
| P2 | O4 `T` token 的 golden 与权威日志文档未同步定义 | D8：固定追加序列、objectId、golden 全量列出；§7 明确同步 `docs/ui/09` 与 `compare_ui_x11.cmake` |
| P2 | V7 grep 命中注释导致误报 | V7：采用活跃代码锚定正则，限定 CRISP 目录 |
| P3 | append-only 顺序无静态保障 | V2：`std::variant_alternative_t` 尾位断言或源码 diff 锚定 |
| P3 | D6 取色清单遗漏 `extendedControlStyle()` | D6：补入该聚合查询 |
| P3 | tool button 后续视觉细化受非虚 `paint()` 限制 | D4：显式登记后续须改基类绘制分派约定 |
| P3 | V10 硬编码本地 `build-b1/` | V10：改为已配置构建目录 |

---

## 1. 交付范围（UI7-MVP）

| 模块 | 内容 | 状态 |
|------|------|------|
| `CtCheckBox` 三态补齐 | `CtCheckState`（Unchecked/PartiallyChecked/Checked）+ `setTristate()` + `checkState()/setCheckState()`；保留二态路径兼容 | 已实现 |
| `CtPushButton` checkable 补齐 | `setCheckable()/isCheckable()/isChecked()/setChecked()` + `onToggled()`；click 与 toggled 分离 | 已实现 |
| `CtToolButton` | text-only 工具按钮：复用 push button 状态机，提供独立类型与 DSL kind；无 icon/menu/popup | 已实现 |
| `CtRadioButton` + `CtButtonGroup` | 单选按钮 + 非 widget 互斥协调器（weak-ref，exclusive-only，UI 线程亲和） | 已实现 |
| 新语义载荷 | `CtCheckStatePayload`（`crisp::input`，`CRISP_EVENT_TYPE`），追加到 `CtSemanticEventSet` 尾部 | 已实现 |
| 声明式 DSL 扩展 | `radio` / `toolbutton` kind；`checked` / `checkable` / `tristate` / `group=ident` 属性；golden 头离线更新 | 已实现 |
| O4 双跑扩展 | 双跑模型纳入新控件，新增 mode-agnostic 日志 token `T`，固定追加序列与 golden | 已实现 |
| 测试 | 新控件单测、DSL golden/字节一致性、双跑 golden；保持手写 test double、无 mock 框架 | 已实现 |

### 1.1 明确不做（Non-Goals）

| 能力 | 依据与理由 |
|------|------------|
| QSS / 运行期 CSS 样式表 | `03 §1.2` 明确不重写；本阶段不引入选择器、解析器或样式表 DSL |
| 富文本 / `QTextDocument` / 多行文档模型 | `03 §1.2` 明确不重写；绘制基元仍只有 `kFillRect` / `kDrawText` |
| 高级容器（QScrollArea/QTabWidget/QStackedWidget/QSplitter/QMainWindow/QDialog） | `03 §1.2:42` 与 `10 §1.1:22` 仍为 Non-Goal；需单独立项先改裁决 |
| Item views / model-view / delegate / selection model | 未纳入权威文档；需新设计文档 |
| 菜单 / 工具栏 / 状态栏 / 全局快捷键 | 未纳入；且 `10` 已登记“无全局输入路由钩子”限制 |
| 高 DPI / IME / 无障碍 / 拖放 / 剪贴板 / tooltip | 未纳入；涉及坐标语义与事件载荷扩展，独立立项 |
| 平台层改动（Win32/X11/Wayland/Qt host） | UI7 纯核心层增量；平台层零改动 |
| 构建期代码生成 / moc / qmake / wayland-scanner | `AGENTS.md` 原则 6；DSL 产物仍为离线工具产出后审计提交的普通源码头 |
| Qt 源码级 API 兼容（同名类/同名枚举/copy Qt 实现） | 项目目标是对标行为语义，不复制 Qt 内部实现 |
> **后续裁决覆盖（docs/ui/19 rev.1）**：「Qt 源码级 API 兼容」修订为形态 A——`CtFoo` 类名 1:1 映射 + 可选 `crisp::ui::compat` Qt 风格门面（不链接 QtWidgets、无 moc/QObject）；高级容器、菜单/工具栏/状态栏、ItemViews 与对话框的 Non-Goal 按波次解除，顺序为先 W1 原子控件、后 W0 兼容层与布局/容器骨架；QSS、富文本、高 DPI/IME/无障碍/拖放/剪贴板/tooltip 仍维持不做。

---

## 2. 与既有裁决的偏差登记

| # | 既有裁决 | UI7 落地 | 裁决性质 |
|---|----------|----------|----------|
| 1 | `03 §1.2:43` “全部 QWidget 派生控件暂不重写” | UI6 已追加 checkbox/scrollbar/combo；UI7 继续**追加非容器基础控件**，不重写 Qt 全部派生类 | 增量演进；不改 `03 §1.2` 的富文本/QSS/高级容器 Non-Goal |
| 2 | `CtButtonState` 只有 `kNormal/kHovered/kPressed/kDisabled` | checkable 是**正交 bool 标志**，不新增 enum 值，style 接口不变 | 避免污染既有状态机；视觉差异由控件绘制内框表达 |
| 3 | `CtToggledPayload` 为 `bool checked` | 保留 bool 语义；三态变化另发 `CtCheckStatePayload`。`Checked↔Partial` 因 `isChecked()` 真值变化**会发** toggled；`Unchecked↔Partial` 不发 | 兼容旧 handler；新载荷 append-only |
| 4 | `CtFocusChain` 无显式 remove，靠 `pruneDead()` 惰性剔除 | `CtButtonGroup` 提供显式 `remove()`，并嵌入 `CtThreadAffinity` | **登记偏差**：group 需要及时解除互斥关系，且不能只等下次点击 |
| 5 | UI6 combo 下拉为子 widget，非平台 popup | UI7 不引入任何 popup；tool button 明确无菜单 | 保持 `10 §1.1` 范围纪律 |
| 6 | O4 双跑日志只有 `C/E/F` | 追加 `T <objectId> <state>`；不记录文本字节、不记录时间戳 | mode-agnostic golden 扩展；同步 `docs/ui/09 §2/§4` |
| 7 | 单选按钮视觉应为圆形 indicator | 当前绘制基元无 ellipse；MVP 用 `kFillRect` 条带近似圆形，中心填充点区分 | **登记偏差**：视觉近似，行为对齐优先；椭圆基元留待 UI2 扩展 |

---

## 3. 与 Qt Widgets 的行为对齐矩阵

| Qt 行为/API | CRISP UI7 对齐方式 | 明确不对齐 |
|-------------|-------------------|------------|
| `QAbstractButton::checkable/checked` | `CtPushButton`/`CtToolButton` 提供 `isCheckable/setCheckable/isChecked/setChecked` | 不提供 Qt 的 autoExclusive 位（由 `CtButtonGroup` 承担） |
| `QAbstractButton::clicked` | `CtClickPayload`，按下点坐标，四条件完成 click | 不改变现有 `CtClickPayload` 字段 |
| `QAbstractButton::toggled(bool)` | `CtToggledPayload`；仅 `isChecked()` 真值变化时发，含 `Checked↔Partial` | 不把 partial 映射成 bool true |
| `QCheckBox::tristate` | `isTristate/setTristate` + `CtCheckState` 三态循环 | 不提供 Qt 的 `Qt::CheckState` 枚举值本身 |
| `QCheckBox::stateChanged(int)` | `CtCheckStatePayload`；状态真变化才发，先于 toggled | 不提供 int 语义值，使用强类型 enum |
| `QRadioButton` 互斥 | `CtRadioButton` + `CtButtonGroup`；点击已 checked 的 radio 不产生事件 | 不支持 non-exclusive group |
| `QButtonGroup` 生命周期 | group 与 radio 双向 weak_ptr，无强引用环；生成结构强持有 group | 不提供 Qt 的 id/int 绑定 |
| `QToolButton` | `CtToolButton` 独立类型，text-only，可 checkable | 无 icon/menu/popup/toolButtonStyle |
| `QStyle` 状态委托 | 复用 `CtStyle::textColorForState()` 与 `CtExtendedControlStyle` | 无 QSS、无选择器、无运行期解析 |
| 焦点/禁用 | 复用 `CtFocusChain` 与基类 `dispatchInput` 门禁 | 不新增全局输入路由 |
| 声明式 UI | 离线 DSL 产出已审计普通头；新增 kind/属性 | 不产出运行时解析、不引入构建期生成 |

---

## 4. 关键设计决策

### D1：`CtCheckStatePayload` 与 append-only 语义集合

- 新建 `src/event/ct_check_state_payload.h`，定义：

  ```cpp
  enum class CtCheckState : std::uint8_t {
      kUnchecked = 0,
      kPartiallyChecked = 1,
      kChecked = 2,
  };

  struct CtCheckStatePayload final {
      CtCheckState state = CtCheckState::kUnchecked;
  };
  ```

- 文件末尾 namespace 外注册 `CRISP_EVENT_TYPE(crisp::input::CtCheckStatePayload, "UiCheckStateChanged")`。
- 在 `src/ui/ct_dispatcher_registry.h` 的 `CtSemanticEventSet` **尾部**追加该类型；不得插入或重排既有六类。
- `ct_widget_base.h` 追加 `bindCheckStateChangedHandler()` 便利模板（照抄现有六个 bind 方法）。
- `CtToggledPayload` 不变：`isChecked()` 真值变化才发；`kPartiallyChecked` 视为 `isChecked()==false`，因此 `Checked↔Partial` 会发 toggled，`Unchecked↔Partial` 不发。
- 新增载荷是 header-only，不改 `src/event/CMakeLists.txt`。

### D2：`CtCheckBox` 三态语义

- 新增 API：

  ```cpp
  CtCheckState checkState() const noexcept;
  void setCheckState(CtCheckState state);
  bool isTristate() const noexcept;
  void setTristate(bool enabled);
  CtHandlerToken onCheckStateChanged(CtHandler<CtCheckStatePayload> handler,
                                     std::string_view name = {});
  ```

- `isChecked()` 保留，等价于 `checkState() == CtCheckState::kChecked`。
- 二态模式点击：`kUnchecked ↔ kChecked`。
- 三态模式点击循环：`kUnchecked → kPartiallyChecked → kChecked → kUnchecked`。
- `setChecked(bool)` 兼容入口：`true → kChecked`，`false → kUnchecked`；可把 partial 拉到对应端点。
- 状态×事件表（唯一权威；顺序固定为 **check-state 先，toggled 后**）：

  | From → To | `CtCheckStatePayload` | `CtToggledPayload` | `markDamage` |
  |---|:---:|:---:|:---:|
  | Unchecked → Partial | 是(1) | 否 | 是 |
  | Partial → Checked | 是(2) | 是(true) | 是 |
  | Checked → Partial | 是(1) | 是(false) | 是 |
  | Partial → Unchecked | 是(0) | 否 | 是 |
  | Unchecked → Checked | 是(2) | 是(true) | 是 |
  | Checked → Unchecked | 是(0) | 是(false) | 是 |
  | 同态调用 | 否 | 否 | 否 |

- `setTristate(false)` 从 `kPartiallyChecked` 收敛到 `kUnchecked`，发 `CtCheckStatePayload(0)` 与 damage，不发 toggled；从 `kUnchecked/kChecked` 调用不发事件。
- 程序化 setter 与点击走同一套状态迁移函数；事件只在状态真变化时发。
- paint/hit-test 仍共用 `boxRect()`；partial 用同一 check mark 颜色画更小的实心方块，不新增 style 字段。
- 禁用门禁继续由 `CtWidgetBase::dispatchInput()` 统一负责，控件内不重复判断。

### D3：`CtPushButton` checkable

- 新增 API：

  ```cpp
  bool isCheckable() const noexcept;
  void setCheckable(bool checkable);
  bool isChecked() const noexcept;
  void setChecked(bool checked);
  CtHandlerToken onToggled(CtHandler<CtToggledPayload> handler,
                           std::string_view name = {});
  ```

- click 完成条件与 payload 字段完全沿用 UI4；checkable 只改变释放后的状态迁移。
- checkable 且 clicked：完成 click 后切换 `m_checked` 并发 `CtToggledPayload`；顺序固定为 **click 先，toggled 后**。
- `setChecked(bool)` 只发 toggled，不发 click；当 `isCheckable()==false` 时，程序化 `setChecked(true)` 不改状态、不发事件（显式 `setCheckable(true)` 后才允许置 checked）。
- `setCheckable(false)` 强制 `m_checked=false`（若原为真则发一次 toggled false）。
- `setEnabled(false)` 继续清 `m_armed` 并迁移到 `kDisabled`；保留 `m_checked`，不因禁用发 toggled。
- paint 中 checked 态用 `borderColor()` 画一圈内缩 2px 的边框条带，与 `kPressed` 的外框区分；不新增 `CtButtonState`。

### D4：`CtToolButton`

- `CtToolButton : public CtPushButton`，工厂：

  ```cpp
  static std::shared_ptr<CtToolButton> create(
      const std::shared_ptr<CtWidgetBase>& parent, std::u16string text = {});
  ```

- text-only：不新增 icon、menu、popup、toolButtonStyle、arrow 类型。
- 直接继承 push button 的 click/checkable/toggled/焦点/禁用/绘制语义；独立类型用于 DSL 映射。
- `sizeHint()`/`paint()` 首版不覆写；这是登记偏差。后续若要独立视觉，须先修改基类绘制分派约定（当前 `paint()` 非 virtual），不得在本阶段偷渡。

### D5：`CtRadioButton` 与 `CtButtonGroup`

- `CtRadioButton` 独立派生 `CtWidgetBase`；始终 checkable：

  ```cpp
  static std::shared_ptr<CtRadioButton> create(
      const std::shared_ptr<CtWidgetBase>& parent, std::u16string text = {},
      const std::shared_ptr<CtButtonGroup>& group = {});
  bool isChecked() const noexcept;
  void setChecked(bool checked);
  void setGroup(const std::shared_ptr<CtButtonGroup>& group);
  CtHandlerToken onToggled(CtHandler<CtToggledPayload> handler,
                           std::string_view name = {});
  ```

- `CtButtonGroup` 是非 widget 协调器，exclusive-only：

  ```cpp
  static std::shared_ptr<CtButtonGroup> create();
  void add(const std::shared_ptr<CtRadioButton>& radio);
  void remove(const std::shared_ptr<CtRadioButton>& radio);
  void notifyChecked(const CtRadioButton* sender);
  ```

- 双向 weak_ptr：group 持有 `std::vector<std::weak_ptr<CtRadioButton>>`，radio 持有 `std::weak_ptr<CtButtonGroup>`；无强引用环。生成结构的 group 成员是唯一强所有者（见 D7）。
- 身份比较用 `weak_ptr::owner_before`，与 `CtFocusChain` 一致。
- 线程契约：`CtButtonGroup` 嵌入 `crisp::event::CtThreadAffinity`，`create()` 必须在 UI 线程调用；`add/remove/notifyChecked` 私有 `assertSameThread()` 守门；radio 的 `setGroup()`/`setChecked()` 走 radio 自身 affinity 守门。
- 点击 unchecked radio：先设自身 checked 并发 `toggled(true)`，再调用 group `notifyChecked()`；group 按插入顺序把其他 checked radio 置 false 并发 `toggled(false)`。顺序固定，供 O4 golden 使用。
- 点击已 checked radio：无状态变化、无事件、不通知 group。
- 程序化 `setChecked(false)` 不触发 group 反向补齐；程序化 `setChecked(true)` 走与点击相同的互斥路径。
- `remove()` 后该 radio 不再参与互斥；过期 weak_ptr 在 `notifyChecked()` 中惰性跳过。
- radio indicator 复用共享 `controlIndicatorRect()` 几何，用 4 条 `kFillRect` 边框条带近似圆形，checked 时中心再填一个点（共 5 次 fillRect）；paint/hit-test 共用该几何。

### D6：样式与绘制边界

- 不新增 `CtStyle` 虚方法；不新增 `CtExtendedControlStyle` 字段。
- 所有新控件通过 `effectiveStyle()`、`extendedControlStyle()`、`textColor()`、`backgroundColor()`、`borderColor()`、`borderWidth()`、`textColorForState()` 取色；partial 方块与 radio indicator 复用 `checkMark`/`checkBoxBoxFill` 等现有字段。
- 新视觉状态由已有颜色 + 几何条带表达，保证 deterministic pixel test 可做。
- `boxRect()` 类函数仍是选择类控件 hit-test/paint/sizeHint 的唯一真源。
- 所有 mutator 首行 `assertSameThread()`；热路径（press/release/toggle 到 payload 入队前）零堆分配。

### D7：DSL 扩展（lexer/parser/AST/emitter 全契约）

- 合法 kind 白名单追加 `radio`、`toolbutton`。
- 属性扩展：

  | 属性 | 允许 kind | 语义 |
  |------|-----------|------|
  | `checked` | `checkbox` / `button` / `toolbutton` / `radio` | 初始 checked；对 `button`/`toolbutton` 隐含 `checkable=true` |
  | `checkable` | `button` / `toolbutton` | 显式开启 checkable |
  | `tristate` | `checkbox` | 开启三态 |
  | `group=ident` | `radio` | 按标识符归入同一 `CtButtonGroup` |

- `group=ident` 使用 **word token**，不是字符串 token：`group` 识别为属性关键字，后续 `=` 为既有 symbol，ident 经 lowerCamelCase 与保留字校验；同名 group 复用。
- DSL 文本当前仅支持 BMP Unicode 标量；生成阶段对非法 UTF-8、overlong、surrogate、非 BMP 及裸控制字符报错，避免产出 C++17 非法 UCN。AST 节点是离线工具的纯 POD，公开字段保留无 `m_` 前缀（代码规范显式豁免）。
- AST：`CtUi6Widget` 追加 `bool checkable=false`、`bool tristate=false`、`std::string group`；既有 `checked/items` 不变。
- Parser：新关键字与现有属性一样顺序无关；`checked` 仅对上表 kind 合法，`checkable` 仅对 button/toolbutton 合法，`tristate` 仅对 checkbox 合法，`group` 仅对 radio 合法；错用抛 `std::runtime_error` 并以非零退出。
- Emitter：
  - prologue 追加 `ct_button_group.h`、`ct_radio_button.h`、`ct_tool_button.h` include。
  - 生成结构按 group 首次出现顺序追加强持有成员，例如 `std::shared_ptr<CtButtonGroup> groupMainChoice;`；变量名由 ident 首字母大写得到，确定性且唯一。
  - build 函数**先**创建所有 group（`ui.groupX = CtButtonGroup::create();`），再创建控件；radio 创建时传入对应 group 成员。
  - 对 button/toolbutton 若存在 `checked`，必须先发 `setCheckable(true)` 再发 `setChecked(true)`；`checkable` 单独存在时只发 `setCheckable(true)`；对 checkbox/radio，`checked` 只发 `setChecked(true)`；`tristate` 发 `setTristate(true)`。
- `GoldenDialog.ui` 与 `GoldenDialog_ui_builder.h` 同步更新：至少覆盖 2 个同组 radio、1 个 toolbutton、1 个 checkable button、1 个 tristate checkbox；golden 头中 group 成员必须可见。
- 生成头仍是**已提交普通源码**；`test_ui6_builder.cpp` 的字节一致性用例继续锁定工具输出与已提交头一致。

### D8：O4 双跑扩展（固定序列与 golden）

- 双跑模型新增强持有成员：radio group、2 个 radio、toolbutton、checkable button、tristate checkbox；语义 handler token 同样强持有。
- 新增对象按既有控件之后创建，objectId 固定为：radio1=5、radio2=6、toolbutton=7、checkable button=8、tristate checkbox=9；既有 label/button/edit 的 objectId 不变。
- 新控件几何（root-local）：
  - radio1 `(10,80,80,20)`，radio2 `(100,80,80,20)`
  - toolbutton `(10,110,80,24)`，checkable button `(100,110,80,24)`
  - tristate checkbox `(10,145,120,20)`
  - root 扩为 `300x220`；既有三控件几何不变。
- 日志 token 扩展：`T <objectId> <state>`，state 为 `0=Unchecked / 1=PartiallyChecked / 2=Checked`。
  - checkbox 绑定 `onCheckStateChanged`，直接记录 state。
  - radio / push button / tool button 绑定 `onToggled`，映射 `false→0`、`true→2`。
  - 每个逻辑状态变化只产生一条 `T`；checkbox 不再额外把 toggled 记成第二条。
- 固定序列在 `docs/ui/09 §2` 原 3 步之后**追加** 5 步，不改动原 6 行日志：
  1. 点击 toolbutton widget-local `(10,12)` → `C 10 12` + `T 7 2`
  2. 点击 checkable button widget-local `(10,12)` → `C 10 12` + `T 8 2`
  3. 点击 tristate checkbox widget-local `(10,10)` 两次 → `T 9 1` + `T 9 2`
  4. 点击 radio1 widget-local `(10,10)` → `T 5 2`
  5. 点击 radio2 widget-local `(10,10)` → `T 6 2` + `T 5 0`（自身先，group 后）
- 完整期望 golden（UI7 定稿时 15 行；UI8 W1-b 覆盖为 19 行，追加步骤见 `docs/ui/09` §2/§4）：

  ```text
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

- 不记录文本字节、不记录时间戳，保持 mode-agnostic。Win32 / Qt / X11 三份输入序列同步；`docs/ui/09 §2/§4`、`tests/ui/compare_ui_x11.cmake` 与 `tests/ui/compare_ui_dual.cmake` 的 golden 同步更新；无 Qt 时也走 golden 校验，不允许 skip。
- `compare_ui_dual.cmake` 先对 Win32/Qt 日志分别做 15 行 golden 校验，再做两后端字节比对；两份 comparator 的 golden 文本必须一致。

### D9：测试与验收口径

- 每个新控件覆盖：初态、状态迁移、事件字段与顺序、disabled 门禁、hit-area 与绘制框一致、style 改动后几何跟随、零分配热路径。
- `CtCheckBox` 额外覆盖 D2 状态×事件表全部行与 `setTristate(false)` 收敛。
- `CtButtonGroup` 覆盖：互斥、两组独立、移除后不再互斥、weak_ptr 过期安全、事件顺序、跨线程拒绝。
- DSL 覆盖：新 kind/属性合法、错用拒绝、group 强持有成员存在、golden 字节一致、已提交头与工具输出一致。
- 双跑覆盖：三类后端都有非空日志且逐字节等于 15 行 golden；无 `***Skipped` / `***Not Run`。

---

## 5. 类与接口清单（精确签名，骨架可编译复核）

```cpp
// src/event/ct_check_state_payload.h
enum class CtCheckState : std::uint8_t;
struct CtCheckStatePayload final;

// src/ui/ct_check_box.h - additive API only
CtCheckState checkState() const noexcept;
void setCheckState(CtCheckState state);
bool isTristate() const noexcept;
void setTristate(bool enabled);
CtHandlerToken onCheckStateChanged(CtHandler<CtCheckStatePayload> handler,
                                   std::string_view name = {});

// src/ui/ct_push_button.h - additive API only
bool isCheckable() const noexcept;
void setCheckable(bool checkable);
bool isChecked() const noexcept;
void setChecked(bool checked);
CtHandlerToken onToggled(CtHandler<CtToggledPayload> handler,
                         std::string_view name = {});

// src/ui/ct_tool_button.h
class CtToolButton final : public CtPushButton {
public:
    static std::shared_ptr<CtToolButton> create(
        const std::shared_ptr<CtWidgetBase>& parent,
        std::u16string text = {});
    explicit CtToolButton(const std::shared_ptr<CtWidgetBase>& parent,
                          std::u16string text);
};

// src/ui/ct_radio_button.h
class CtButtonGroup;
class CtRadioButton final : public CtWidgetBase {
public:
    static std::shared_ptr<CtRadioButton> create(
        const std::shared_ptr<CtWidgetBase>& parent,
        std::u16string text = {},
        const std::shared_ptr<CtButtonGroup>& group = {});
    bool isChecked() const noexcept;
    void setChecked(bool checked);
    void setGroup(const std::shared_ptr<CtButtonGroup>& group);
    CtHandlerToken onToggled(CtHandler<CtToggledPayload> handler,
                             std::string_view name = {});
};

// src/ui/ct_button_group.h
class CtButtonGroup final {
public:
    static std::shared_ptr<CtButtonGroup> create();
    void add(const std::shared_ptr<CtRadioButton>& radio);
    void remove(const std::shared_ptr<CtRadioButton>& radio);
    void notifyChecked(const CtRadioButton* sender);

private:
    bool assertSameThread() const noexcept;
    crisp::event::CtThreadAffinity m_affinity;
    std::vector<std::weak_ptr<CtRadioButton>> m_radios;
};
```

所有公开 API 使用英文 Doxygen 注释；新增源文件遵循 `#pragma once`、`.h/.cpp` 分离、UTF-8 无 BOM、LF、`m_` 成员前缀、`lowerCamelCase` 方法名。

---

## 6. 验收标准 V1–V12（可机械检查）

| ID | 判据 |
|----|------|
| V1 | 既有 `CtCheckBox` 二态调用点源码零改动；`isChecked()/setChecked(bool)/onToggled()` 二态行为保持兼容 |
| V2 | `CtSemanticEventSet` 仅在尾部追加 `CtCheckStatePayload`；用 `CtEventSet::any_type` 对既有六类与尾位逐项加 `std::variant_alternative_t<N, ...>` 同型静态断言（N=0..6），并用源码 diff 确认前六类未重排 |
| V3 | 新增控件全部通过工厂创建，构造函数不触碰对象树；mutator 有 `assertSameThread()`；`CtButtonGroup` 嵌 `CtThreadAffinity` |
| V4 | `CtButtonGroup` 与 radio 双向 weak_ptr 无强引用环；DSL 生成结构强持有 group；`remove()` 后互斥关系解除 |
| V5 | 点击已 checked radio 不发事件；互斥通知顺序固定为“自身 true → 其他按插入顺序 false”；`setTristate(false)` 按 D2 收敛 |
| V6 | DSL 新 kind/属性错用均非零退出；golden 头含 group 强持有成员且与离线工具输出字节一致；无构建期 C++ 生成 |
| V7 | 在 `CMakeLists.txt`/`src`/`tests`/`tools`/`cmake` 上以活跃代码锚定正则检查 `^[[:space:]]*(add_custom_command|qt_wrap_cpp)`、`AUTOMOC[[:space:]]+ON`、`wayland-scanner`、活跃 `Q_OBJECT` 均为空（注释不计数） |
| V8 | O4 三类后端日志非空、无 skip，逐字节等于 D8 的 15 行 golden；无时间戳/文本字节进入日志 |
| V9 | 新控件单测覆盖 D2 状态表、payload 字段与顺序、disabled、hit-test、style 跟随、零分配热路径；group 覆盖线程拒绝 |
| V10 | 本地 `ctest --test-dir <configured-build-dir> --output-on-failure` 全绿，且目标数不减少 |
| V11 | 代码审计无 `[MUST]`；架构/设计审查无 `[P1]/[P2]`；所有 `[WARN]` 闭环或登记豁免 |
| V12 | `docs/ui/README.md`、`docs/status.md`、`docs/ui/09 §2/§4` 同步；W-UI2–5 仍标为未开始，不混淆阶段 |

---

## 7. 文档同步清单

- 新建本文件 `docs/ui/18-ui7-basic-widgets-architecture.md`（rev.2）。
- `docs/ui/README.md` 文档系列追加第 18 行；里程碑表追加 UI7 提案行。
- `docs/status.md` 待办路线追加 UI7 提案行，并明确 W-UI2–5 未开始。
- `docs/ui/09-ui3-o4-dual-run.md` §2 追加固定序列 5 步、§4 golden 更新为 15 行；`tests/ui/compare_ui_x11.cmake` golden 同步。
- 编码完成后在本文件回写 `IMPLEMENTED_READY_FOR_CI`，CI 全绿后回写 `DEPLOYED_OK`。
- 若后续要推进高级容器/QSS/item views/富文本，必须分别新建设计文档，并在 `03 §1.2` / `10 §1.1` 修订 Non-Goal 裁决；本文件不代做该裁决。

---

DEPLOYED_OK
