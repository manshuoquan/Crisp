# UI6 扩展控件 + 声明式 UI 工具（crisp::ui）架构规范

> 权威规范：`docs/ui/03-rewrite-proposal.md` §4.4/§4.5（控件与样式接口）与 `docs/ui/08-ui5-architecture.md` §5（UI6 范围：扩展控件 + 声明式 UI 工具）。本文件是 UI6 的**权威架构规范**与实现依据：对齐 07/08 的"裁决与偏差登记"惯例，编码 agent 照抄即落地。
> 前置：UI1-UI5 + O4 全部 DEPLOYED_OK（`docs/ui/README.md` 里程碑表）。UI6 为**可选**里程碑。

---

## 1. 交付范围（UI6）

| 模块 | 内容 | 状态 |
|------|------|------|
| `CtCheckBox` | 复选框：checked/unchecked/disabled 状态机，点击切换 + `CtToggledPayload` 语义事件 | 设计 |
| `CtScrollBar` | 滚动条：水平/垂直、value/min/max/step、拖拽 thumb + `CtScrollChangedPayload`；**不做**滚动容器 | 设计 |
| `CtComboBox` | 组合框：只读下拉，折叠态显示当前项，点击展开列表，选择发 `CtSelectionChangedPayload`；**不做**可编辑/滚动视图 | 设计 |
| 新语义载荷 | `CtToggledPayload` / `CtScrollChangedPayload` / `CtSelectionChangedPayload`（`crisp::input`） | 设计 |
| 声明式 UI 工具 | 轻量行式 .ui DSL → **离线辅助产出**原生 C++ 构建代码，经审计后作为普通源码提交（构建期零生成、无运行时解析、无 moc/qmake） | 设计 |

### 1.1 明确不做（Non-Goals）

| 能力 | 依据 |
|------|------|
| QStackedWidget / QTabWidget / 滚动容器（QScrollArea） | 03 §1：高级容器控件**暂不重写**（UI5+ 扩展；清单外不实现） |
| 可编辑组合框（输入式 combo） | 03 §4.4 未列；UI6 只读下拉 |
| 运行时 XML 解析 / QML 式解释器 | 03 §5 / `qt6-xml-ui-and-event-system.md` §1：uic 思路 = 离线产出可审计 C++，非构建期生成、非运行时解释 |
| 平台层改动 | UI6 纯核心层 `crisp::ui`（零 Qt/Win32 新增依赖） |
> **后续裁决覆盖（docs/ui/19 rev.1）**：表中 QStackedWidget / QTabWidget / 滚动容器（QScrollArea）等高级容器按波次纳入实现（先 W1 原子控件，再 W0 布局/容器骨架）；UI6 的离线 host 工具与行式 DSL 规则不变，运行时 XML/QML 解释器仍不做。

---

## 2. 与 03/08 草案的偏差登记

| # | 草案 | 落地裁决 | 原因 |
|---|------|----------|------|
| 1 | 03 §1 高级容器"暂不重写" | UI6 **仍不重写**容器；只新增 3 个非容器扩展控件 | 保持范围纪律；滚动容器需复杂 hit-test/视口裁剪，非 UI6 可选范围 |
| 2 | 03 未定声明式工具形态 | **独立 host 离线工具**（`tools/ui6_builder/`，C++17 可执行）→ 产出经审计后提交的普通 C++ 头；CMake 只编译，不生成 | 对齐 AGENTS"无构建期代码生成"；行式 DSL 无解析器依赖（§4） |
| 3 | 03 未列新语义载荷 | `CtToggledPayload`/`CtScrollChangedPayload`/`CtSelectionChangedPayload` 三个新载荷（`crisp::input`，CRISP_EVENT_TYPE） | UI6 控件语义事件需要（仿 UI4 §3.2） |
| 4 | §3.2 轨道点击（thumb 外） | **不跳转**（no-op）——UI6 只做 thumb 拖拽，保持控件最小 | U6-D4 范围纪律；后续若需 page-on-track 再加 |
| 5 | Qt uic 用 XML | **行式 DSL（非 XML）**：C++17 无第三方 XML 解析器；手写词法/递归下降解析器约 200 行即可，且有界可测 | 避免 XML 依赖与运行期解析；工具仅离线使用 |

---

## 3. 关键契约

### 3.1 CtCheckBox

```
状态：kUnchecked / kChecked / kDisabled（显式，仿 CtPushButton 状态机）
输入：onMouseInput — kPress 命中框内 → 切换 checked（!checked），发 CtToggledPayload
绘制：paint(CtPainter&, rect) — 背景 + 边框 + 框内勾选标记 + 右侧文本（style 查询）
sizeHint：文本 metrics + style frame + 固定框宽 kCheckBoxBoxSizePx（16×16）
线程：CtWidgetBase 既有契约（assertSameThread）
```

- 点击切换是**纯逻辑**（离屏可测，无平台）。
- `setChecked(bool)` 显式设置（markDamage + 语义事件）；`isChecked()`。
- 文本右侧对齐框；`onToggled(handler)` → `bindToggledHandler` → `CtToggledPayload{checked}`。

### 3.2 CtScrollBar

```
方向：kHorizontal / kVertical（构造定）
范围：min/max（value ∈ [min, max]），step
拖拽：thumb 位置 = (value-min)/(max-min) × (trackLen - thumbLen)；press 命中 thumb → 拖动 → 发 CtScrollChangedPayload
输入：onMouseInput（press 定位/拖动 thumb、move 跟随、release 结束）、onKeyInput（ArrowUp/Down 或 Left/Right 步进 step、PageUp/Down 大步）
绘制：track + thumb（style 背景/边框色）
sizeHint：固定厚度（kScrollBarThicknessPx=16）× 长度（横向 100 / 纵向 100 可配置）
线程：既有契约
```

- **不做**自动滚动容器：CtScrollBar 是独立控件，应用把 value 变化连接到目标内容偏移。
- `setValue(v)` 钳制到 [min,max]；`value()/min()/max()/setRange(min,max)`。
- 拖动状态机（pressed/dragging/idle）纯逻辑可测：注入 press/move/release 载荷断言 value 变化。
- `onScrollChanged(handler)` → `CtScrollChangedPayload{value, min, max}`。

### 3.3 CtComboBox

```
状态：kClosed（折叠）/ kOpen（展开）——显式状态，数据可测
折叠态：显示当前项文本（label 式绘制，frame + 下拉箭头）
展开态：combo 几何**临时扩展** = 头部 + 下拉列表区域（`applyOpenGeometry()`，收起时还原为 owner 给的头部矩形 `m_headerRect`）；列表项是 combo 的 CHILDREN
       （CtWidgetBase 对象树弱引用；折叠态 hidden、展开态 visible + 子布局 relayout）
输入：onMouseInput — 头部点击 → 切换 kClosed/kOpen；展开态经 childAt 命中列表项
      （坐标换算为 widget-local 后）→ 选择收起 + CtSelectionChangedPayload
      键控（onKeyInput，combo 必须 focusable + 入焦点链——O4 键路由只投给 chain->current()）：
      ArrowUp/ArrowDown → currentIndex ±1（高亮移动，不收起）；Enter → 确认选择收起；
      Escape → 取消收起；Tab 经焦点链离开 → 收起（focus lost）
数据：addItem(u16string) / itemCount() / currentIndex() / setCurrentIndex(i)
绘制：折叠态画当前项 + 箭头；展开态画列表（子项高亮 current）
sizeHint：frame + 最长项文本 metrics + 箭头宽 kComboBoxArrowWidthPx=16 + gap
线程：既有契约
```

- 展开/收起是显式状态（kClosed/kOpen，数据可测）。
- 列表用**简单纵向排布**（无滚动容器）；项数超可视高度时截断（UI6 不做滚动）。
- `onSelectionChanged(handler)` → `CtSelectionChangedPayload{index, text}`。
- **外部点击收起 = 明确不做**（UI6 已知限制，U6-D7）：O4 契约下控件只收到路由到自己的载荷（`childAt` 命中测试把 combo 几何外的点击路由给其他控件），CRISP 无全局输入路由钩子；收起路径 = 列表项选择 / Escape / Tab 焦点链离开。登记为偏差，未来若需"点击外部收起"要加全局路由钩子（不在 UI6 范围）。
- 键控契约要求 combo 参与焦点链（`focusable()` + `chain->add(combo)`）；展开态键控经 combo 自身 `onKeyInput` 处理（O4 §3.2 键路由：非 Tab 键只投给 `chain->current()`，故 combo 必须是焦点持有者）。

### 3.4 新语义载荷（crisp::input）

- `CtToggledPayload { bool checked; }` — `CRISP_EVENT_TYPE(crisp::input::CtToggledPayload, "UiToggled")`
- `CtScrollChangedPayload { int value; int min; int max; }` — `"UiScrollChanged"`
- `CtSelectionChangedPayload { int index; std::u16string text; }` — `"UiSelectionChanged"`（text 非热路径，仿 CtTextChangedPayload）

> 实现细节（照抄既有载荷先例 ct_click_payload.h）：每个新载荷头文件 include `ct_event.h`（CtEventTraits 主模板）+ `ct_type_key.h`（CRISP_EVENT_TYPE 宏）；宏调用在 `namespace crisp::input` **外**的文件作用域（宏自身展开 `namespace crisp::event { ... }`）。载荷类零堆分配值语义（`CtSelectionChangedPayload` 的 text 字段除外——用户编辑动作，非热路径）。

> 三个载荷均加入 `CtSemanticEventSet`（`ct_dispatcher_registry.h`）——`CtSemanticEventSet = CtEventSet<Click, TextChanged, Focus, Toggled, ScrollChanged, SelectionChanged>`。**向后兼容**：既有载荷不变，集合扩展不破坏已编译调用方（`CtEventSet` 是编译期闭合集，只增不改，`emitSemantic<T>` 的 `static_assert(contains<T>)` 编译期验证）。

### 3.5 声明式 UI 工具（CtUiBuilder）

**形态裁决（开放问题 #2 定案、rev.2 无构建期生成修正）：独立 host 离线工具 `tools/ui6_builder/ui6_builder.cpp`（C++17 可执行）**。

- 输入：`.ui` 行式 DSL 文件（**UTF-8 无 BOM、LF 行尾**——输入归一化是"两次生成字节一致"验收的前置，见 §4）。
- 输出：`<Name>_ui_builder.h`——**声明 + inline 构建函数**，调用既有 `CtWidgetBase::createWidget` / `CtBoxLayout::addWidget` / `CtFocusChain::add` / `setFocusable` / `setText` / `setChecked` / `addItem` 等 API。工具由开发者离线运行，产物经审计后作为普通 C++ 源码提交到仓库；golden 样例提交在 `tools/ui6_builder/GoldenDialog_ui_builder.h`。
- CMake 集成：**无 `add_custom_command`、无 build 目录生成头**；`target_include_directories` 只包含源码目录，`ui6_builder_tests` 与 `ui6_golden_tests` 只编译已提交的普通源码头。
- **无运行时解析、无构建期生成**：`.ui` 只在开发者主动运行离线工具时被消费；CMake/CTest 阶段不调用该工具。
- 工具本体零 Qt/零 Win32，纯 C++17；行式 DSL 用**手写递归下降解析器**（有界、可测：词法单元 + 语法树 + 代码生成三段，各函数 ≤60 行）。
- **生成代码命名规则（定稿）**：生成命名空间 `crisp::ui`；结构名 `<Name>_ui`（`CtMyDialogUi` 例：`Ct` + `<Name>` + `Ui`）；成员名 = DSL 标识符（lowerCamelCase，`name`/`enabled`/`ok`/`choice`）；DSL 标识符只允许 `[a-zA-Z_][a-zA-Z0-9_]*`，大写字母保留给窗口名（→ `Ct` + Name 前缀），其余强制 lowerCamelCase（生成器校验 + 拒绝非规范标识符）。

**DSL 语法（定稿）**：

```
# MyDialog.ui — window 顶层声明
window "MyDialog" {
  vbox {
    label "Name:"
    lineedit "edit" id=name
    hbox {
      checkbox "Enable" id=enabled checked
      button "OK" id=ok
      combobox "select" id=choice { item "A" item "B" }
    }
  }
}
```

**DSL 属性面（定稿，U6-D3）**：首版仅 `id`（控件标识 → 生成结构成员）、`checked`（checkbox 初始勾选）、`items`（combobox 的 `item "..."` 子块）；**不做**样式/几何/信号连接 DSL（样式走 setStyle 调用方、几何走 relayout、信号走调用方 bind 语义 handler——生成器只建树不连线，对齐 UI4"owner 显式 relayout"）。

> **UI8 W1-b 增量注记（docs/ui/20 rev.3 §5.1，权威规范）**：保留上文 U6-D3 历史原文。UI8 逐波扩展 `tools/ui6_builder` 的 `kindType()` 映射与 `key=value` 属性白名单：W1-b 追加 `frame`/`groupbox`/`slider`/`progressbar`/`scrollbar` 五个可解析 kind，属性为 `title`/`shape`/`lineWidth`/`orientation`/`value`/`min`/`max`/`singleStep`/`pageStep`/`textVisible` 及 `checkable`/`checked`/`tristate`/`group`；未知属性、非白名单枚举值、重复属性、非整数数值一律在离线生成期拒绝。仍**不做**样式/几何/信号连接 DSL，仍为离线 host 工具且生成头为普通源码提交；后续波次 kind 映射可先行登记，但 `isKnownKind()` 只允许已实现控件进入解析。`GoldenDialog.ui` 与 `GoldenDialog_ui_builder.h` 随各子波同步。

**生成产物样例**（`MyDialog_ui_builder.h`，inline 函数；行尾 `\n`、UTF-8 无 BOM）：

```cpp
#pragma once
// Generated by ui6_builder — DO NOT EDIT. Source: MyDialog.ui

#include "ui/ct_widget_base.h"
#include "ui/ct_label.h"
#include "ui/ct_line_edit.h"
#include "ui/ct_push_button.h"
#include "ui/ct_check_box.h"
#include "ui/ct_combo_box.h"
#include "ui/ct_box_layout.h"

namespace crisp::ui {

/// Build the widget tree described by MyDialog.ui. `parent` is the owner;
/// returns a struct with one strong reference per `id` widget.
struct CtMyDialogUi {
    std::shared_ptr<CtWidgetBase> root;
    std::shared_ptr<CtLineEdit> name;
    std::shared_ptr<CtCheckBox> enabled;
    std::shared_ptr<CtPushButton> ok;
    std::shared_ptr<CtComboBox> choice;
};

inline CtMyDialogUi buildMyDialogUi(
    const std::shared_ptr<CtWidgetBase>& parent) {
    CtMyDialogUi ui;
    ui.root = CtWidgetBase::create(parent);
    auto vbox = std::make_unique<CtBoxLayout>(CtBoxLayout::Direction::kVertical);
    auto title = CtLabel::create(ui.root, u"Name:");
    vbox->addWidget(title);
    ui.name = CtLineEdit::create(ui.root);
    vbox->addWidget(ui.name);
    ui.enabled = CtCheckBox::create(ui.root, u"Enable");
    ui.enabled->setChecked(true);
    vbox->addWidget(ui.enabled);
    ui.ok = CtPushButton::create(ui.root, u"OK");
    vbox->addWidget(ui.ok);
    ui.choice = CtComboBox::create(ui.root, u"select");
    ui.choice->addItem(u"A");
    ui.choice->addItem(u"B");
    vbox->addWidget(ui.choice);
    return ui;
}

} // namespace crisp::ui
```

> **契约**：
> - 工具产出的源码只调既有公共 API，无 moc/qmake、无宏魔法、无运行时 DSL；**不生成控件类型定义**（对齐原则 6：构建期零生成，工具产物 = 经审计提交的手写等价原生 C++）。
> - 布局 relayout 由**调用方**显式调用（对齐 UI4 §3.3：无 invalidate 递归）。
> - 生成器保证单函数 ≤60 行：超长窗口拆多个 `buildXxxSubtree` inline 函数（生成器按子布局边界自动拆分）。
> - 工具产出的源码同样过代码审计（工具对产出具做校验：未知控件名 / 重复 id / 保留字 id（`root`、`ui`、`parent`、C++ 关键字）→ **离线生成期报错退出非零**）。提交的头**不再**放恒真 `static_assert`（恒真断言无防护价值，重复 id 由离线工具非零退出保证）。
> - 输入归一化（U6-D8）：UTF-8 无 BOM、LF、`#` 注释剥离、行尾空白裁剪、连续空行合并——保证同一 .ui 两次生成字节一致。

### 3.6 新控件 style 查询面与 sizeHint（UI5 开放问题 #7 落地）

UI5 定案"扩展走**追加虚方法**而非配置化"（03 §6 #7）。UI6 给 `CtStyle` 追加**一个**查询方法（U6-D6）：

```cpp
/// (UI6) Style contribution for extended controls: CHECKBOX box / COMBO
/// arrow / SCROLLBAR track+thumb. Returns a small fixed-size struct of
/// colors + sizes; default = deterministic constants (kDefaultPalette
/// extensions). Lookups are PURE data reads (no runtime parsing).
virtual CtExtendedControlStyle extendedControlStyle(const CtWidgetBase& w) const noexcept;
```

- `CtExtendedControlStyle`（值语义 POD，定义于 `ct_style.h`）：`CtColor checkBoxBoxBorder`/`checkBoxBoxFill`/`checkMark`、`CtColor comboArrow`、`CtColor scrollTrack`/`scrollThumb`、`int comboArrowWidthPx`、`int checkBoxBoxSizePx`、`int scrollBarThicknessPx`。`CtBasicStyle` 提供确定性默认值（调色板扩展，编译期常量）。
- **理由**：checkbox 勾选区/箭头/thumb 是"控件自身子区域"，不属于三原色集（text/border/background）；单方法聚合避免每控件一个虚方法（控件数增长 API 不膨胀）。
- **sizeHint 组合公式（定稿）**：
  - `CtCheckBox::sizeHint` = `style.extendedControlStyle(w).checkBoxBoxSizePx + gap + text metrics + style.sizeHint(w)`（gap = `kCheckBoxTextGapPx = 6`）。
  - `CtScrollBar::sizeHint` = `style.sizeHint(w)` 的 padding/border + 固定厚度 `scrollBarThicknessPx`；沿轴长度**可配置**（构造参数 `preferredLengthPx`，默认 100）。
  - `CtComboBox::sizeHint` = `frame + 最长项 metrics + comboArrowWidthPx + gap`（gap = `kComboBoxTextArrowGapPx = 6`）。
- 三控件的 `paint` 仍只经 `effectiveStyle()`（P3）：背景/边框/文本色走既有三原色查询，勾选/箭头/thumb 走 `extendedControlStyle(w)`。

### 3.7 线程与生命周期（全部控件）

- 所有新控件沿用 `CtWidgetBase` 既有契约：工厂创建、`assertSameThread`（debug abort / release no-op）、弱引用树、RAII 析构。
- 语义事件经 `emitSemantic<T>` 同步投递（UI 线程）。

---

## 4. 测试计划

| 测试文件 | 内容 |
|----------|------|
| `tests/ui/test_ct_check_box.cpp` | 点击切换全路径（纯逻辑）、setChecked、disabled gate、CtToggledPayload、绘制像素（框/勾/文本）、零堆分配热路径 |
| `tests/ui/test_ct_scroll_bar.cpp` | value 钳制、拖拽状态机（press/move/release 注入）、step 键、CtScrollChangedPayload、绘制像素 |
| `tests/ui/test_ct_combo_box.cpp` | 展开/收起状态机（鼠标 + 键控 Arrow/Enter/Escape）、选择语义事件、currentIndex、绘制像素、焦点链参与（focusable + Tab 离开收起） |
| `tools/ui6_builder/test_ui6_builder.cpp` | 离线工具单元测试（词法/语法/生成三段）；DSL 黄金样例生成文本与已提交 `GoldenDialog_ui_builder.h` 字节一致 |
| `tools/ui6_builder/test_golden_generated.cpp` | 已提交普通源码头编译 + 构建控件树断言（结构/id/文本/checked/items） |
| CMake 编译规则 | 无 `add_custom_command`；只把已提交 `<Name>_ui_builder.h` 作为普通源码 include 并编译 |

**验收（对齐 03 §5 风格）**：
- 每个控件状态机**表驱动**纯逻辑测试（无平台）。
- 语义事件载荷字段断言。
- PixelBuffer 逐像素断言（绘制委托只经 style，P3——含 `extendedControlStyle` 分支）。
- 离线工具：同一 DSL 两次生成**字节一致**（确定性，U6-D8 输入归一化）；生成文本与已提交 golden 头**字节一致**；已提交头可编译、可构建完整树；非法 DSL（未知控件/重复 id）**离线生成期拒绝（退出非零）**；CMake 阶段不调用工具。
- ctest 新增用例全部加入 `tests/ui/CMakeLists.txt`（`ui_tests` 扩展 + 生成器独立 target `ui6_builder_tests`）。

---

## 5. 决策日志（Decision Log U6-D1–Dn）

| 编号 | 裁决 | 结论（权威） | 依据/落点 |
|------|------|-------------|----------|
| U6-D1 | 声明式工具形态 | **独立 host 离线工具（C++17）**，非模板宏 DSL；产物审计后提交，CMake 不生成 | 03 §5 uic 思路；模板 DSL 难测试/难诊断；离线工具可单测、可确定性复现；AGENTS 原则 6 禁止构建期生成 |
| U6-D2 | DSL 语法 | **行式 DSL（非 XML）** | 无 XML 依赖；手写递归下降有界可测（约 200 行）；uic 用 XML 是 Qt 历史包袱 |
| U6-D3 | DSL 属性面 | **首版仅 id/checked/items**；不做样式/几何/信号 DSL（生成器只建树不连线） | 对齐 UI4 owner 显式 relayout + UI5 setStyle 调用方 |
| U6-D4 | 滚动容器 | **明确不做**（CtScrollBar 独立控件） | 03 §1 高级容器不重写；视口裁剪复杂，非可选范围 |
| U6-D5 | combo 弹出列表所有权 | **列表为 combo 的子控件（children）**，折叠态 hidden，展开态 visible + 子布局 relayout；无平台弹窗 | 复用对象树；纯核心层 |
| U6-D6 | 扩展控件 style 查询 | **CtStyle 追加一个 `extendedControlStyle(w)` 聚合虚方法**（勾选/箭头/thumb 颜色+尺寸，值语义 POD） | UI5 开放问题 #7"扩展走追加虚方法"；单方法聚合避免每控件一虚方法 |
| U6-D7 | 外部点击收起 | **明确不做**（O4 契约下控件只收路由给自己的载荷；CRISP 无全局输入路由钩子）；收起 = 选择/Escape/Tab 焦点链离开 | 登记偏差；未来若需加全局路由钩子（不在 UI6 范围） |
| U6-D8 | 生成器确定性 | **输入归一化**（UTF-8 无 BOM、LF、注释剥离、尾随空白裁剪、连续空行合并）保证两次生成字节一致 | §4 验收"确定性"前置 |
| U6-D9 | combo 需要感知 owner relayout / 焦点离开 | **`CtWidgetBase::setGeometry` 与 `setFocusFlag` 改为 `virtual`**（基类实现不变，派生 override 调用基类后再处理下拉行重排 / 焦点离开收起） | 编码期发现：combo 的 drop 行是 combo 自己的子控件，必须随 owner relayout 重排；Tab 离开收起需观察 kFocusOut。两处均保留基类默认行为，零破坏 |
| U6-D11 | combo 展开态几何 | **展开时 `geometry()` 临时扩展为 头部+列表，收起还原**（`m_headerRect` 保存 owner 给的头部矩形）。理由：O4 路由是 `root->childAt()`，只有 combo 自身矩形覆盖下拉区时真实应用才能用鼠标选值；审查发现 §3.3 与 U6-D10 冲突，以此条统一 | 审查裁决 |
| U6-D12 | checkbox 命中区 | **命中区 = 绘制框**（`boxRect()` 单点定义，paint/sizeHint/hit-test 共用），不再用 x<常量 的近似 | 审查发现点 padding 也切换、点框右半不切换 |
| U6-D13 | style 层不得依赖控件 | 扩展控件尺寸常量下沉到中性头 `ct_extended_style_metrics.h`；`ct_style_basic.h` 不再 include 任何控件头 | 审查发现层次倒置 |
| U6-D14 | 工具输出定位 | 离线工具接受**完整输出路径**并校验文件 stem 与 window 名一致；开发者显式传精确路径，不依赖 CMake OUTPUT | 审查发现 CMake OUTPUT 由 .ui 文件名推得、工具却按 window 名写；rev.2 取消构建期生成 |
| U6-D15 | 生成器无全局可变状态 | one-token pushback 收进 `CtUi6Lexer`（`take()`/`unread()`/`resetPushback()`），删除文件作用域 `g_unread` | style-guide 禁止全局可变状态 |
| U6-D10 | combo 展开态命中测试边界 | 展开态 **不走 `localHitTest`**（drop 行在 combo 自身 rect 之外），直接 `childAt`；折叠态仍 `localHitTest + y < headerHeight()` | 编码期修正：先做局部命中会丢弃落在 rect 外的 drop 行点击（测试 `combo_mouse_click_opens_then_item_pick_commits` 暴露） |
| U6-D16 | 构建期零代码生成（rev.2 修正） | 撤销 `add_custom_command`/build 生成头；golden 头作为普通源码提交；`ui6_builder_tests` 增加生成文本与已提交头字节一致性断言 | 用户指出"无代码生成"原则自相矛盾；AGENTS 原则 6 明确为"无构建期代码生成" |

---

## 6. 开放问题（Open Questions）

| # | 问题 | 倾向方案 | 裁决点 |
|---|------|----------|--------|
| 1 | ~~combo 弹出列表的布局归属~~ | **已定稿（U6-D5/D7）**：列表为 combo 子控件 + 子布局；展开态 relayout 到下拉区域；键控经 combo 自身 onKeyInput（combo 入焦点链）；外部点击收起明确不做 | ✅ 定稿 |
| 2 | ~~生成器输出的命名空间/头名~~ | **已定稿（§3.5）**：`crisp::ui` + `<Name>_ui_builder.h` + `Ct<Name>Ui` 结构 | ✅ 定稿 |
| 3 | ~~生成器 DSL 属性支持面~~ | **已定稿（U6-D3）**：首版仅 id/checked/items | ✅ 定稿 |
| 4 | combo 展开态的下拉列表项 hit-test 坐标换算 | 列表项几何 = combo 头部下偏移（headH）；hit-test 用 childAt（parent-local）+ 换算 | 编码前最终核验（有明确方案，不留空白） |
| 5 | CtExtendedControlStyle 默认值精确数值 | `kCheckBoxBoxSizePx=16` / `kComboBoxArrowWidthPx=16` / `kScrollBarThicknessPx=16` / gap=6 | 编码前在 ct_style_basic.cpp 落常量表（测试锁定） |

---

## 7. 后续

- 编码（编码子agent）→ 代码审计子agent → 修复 → 代码审查子agent → 修复 → 测试部署子agent → `DEPLOYED_OK`。
- UI6 之后：事件系统加固（对象池/flat-map/CtOpaqueEvent）、MT4（work-stealing/CtPromise）、跨平台 Qt 宿主完整双跑（status.md §8 待办）。

---

READY_FOR_REVIEW
