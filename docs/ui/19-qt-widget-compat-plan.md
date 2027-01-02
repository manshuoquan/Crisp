# Qt Widgets 一一对应控件与兼容层规划

> 版本：**rev.1（决策定稿，待实施）**
> 状态：用户已拍板三项决策（形态 A、逐波解除 Non-Goal、W1 原子控件先于 W0 兼容层与布局/容器骨架）；`docs/ui/03` §1.2、`docs/ui/10` §1.1、`docs/ui/18` §1.1 已追加裁决覆盖说明。本文档作为后续 UI 编辑器的控件/属性/信号契约基线。
> 权威前置：`AGENTS.md` 六原则与命名规范；`docs/ui/03-rewrite-proposal.md` §1.2；`docs/ui/07-ui4-architecture.md`；`docs/ui/10-ui6-architecture.md`；`docs/ui/18-ui7-basic-widgets-architecture.md` §1.1；`docs/ui/README.md`。
> 现状基线（截至 `490106e`）：UI1–UI7、O4、RHI1–RHI7、B/W 平台层已落地；CI/Quality/Portable 全绿（W-UI5 `linux-gl-wayland-present` 为既有平台验证豁免）。

---

## 1. 目标与必须正视的策略冲突

### 1.1 用户目标拆解

1. **完成所有 Qt 对应 UI 控件**：以 Qt 6.2.4 Widgets 的公开控件/布局/对话框/ItemViews 清单为参照，按波次补齐 `crisp::ui` 的实现，而非一次性堆类。
2. **设计一一对应的兼容层**：每个 Qt 控件类在 CRISP 中有唯一、名称可机械推导的对应类型，并配套属性、语义事件、DSL kind、双跑日志契约。
3. **服务后续 UI 编辑器**：兼容层的映射清单同时作为编辑器的控件面板、属性表、信号表和离线代码生成器的单一事实源。

### 1.2 与既有裁决的冲突及定案

| 既有裁决 | 出处 | 冲突点 | 定案（rev.1） |
|----------|------|--------|---------------|
| 不做「Qt 源码级 API 兼容（同名类/同名枚举/copy Qt 实现）」，仅对标行为语义 | `docs/ui/18` §1.1 | 本次要求「名字一一对应」 | 采用形态 A：`CtFoo` 1:1 命名映射 + 可选 `crisp::ui::compat` 门面；已在 `docs/ui/18` §1.1 追加裁决覆盖说明 |
| 高级容器（QStackedWidget/QTabWidget/QScrollArea/QSplitter/QMainWindow/QDialog 等）暂不重写 | `docs/ui/03` §1.2、`docs/ui/10` §1.1、`docs/ui/18` §1.1 | 「所有 Qt 对应控件」覆盖这些类 | 正式解除「暂不重写」，按波次推进；已在 `03`/`10`/`18` 追加覆盖说明 |
| ItemViews / model-view / delegate / selection model 未纳入权威文档 | `docs/ui/18` §1.1 | 清单包含 QListWidget/QTreeWidget/QTableView 等 | W3 单独出架构文档后实现，不打包进前两波 |
| 菜单/工具栏/状态栏/全局快捷键未纳入；无全局输入路由钩子 | `docs/ui/18` §1.1、`docs/ui/10` U6-D7 | 编辑器需要菜单/工具栏/弹出层/Escape 外部关闭 | 在 W0/W2 前置增加全局输入路由与 popup/top-level 契约（§3.2） |
| QSS、富文本、高 DPI、IME、无障碍、拖放、剪贴板、tooltip 明确不做 | `docs/ui/03` §1.2、`docs/ui/18` §1.1 | 部分 Qt 控件强依赖 | **继续维持 Non-Goal**；对应控件以纯文本/最小语义实现并登记偏差，或明确排除（§4 E 组） |

> **硬底线不变**：C++17 / CMake、无 moc / qmake / 构建期代码生成、核心层零 Qt/Win32 依赖、类型安全事件 + `CtTrace`、RAII 所有权、热路径零堆分配、所有自定义类型 `Ct` 前缀与 `crisp` 命名空间（兼容层例外须显式批准）。

---

## 2. 兼容层形态与命名决策

### 2.1 现状：天然的一一对应命名规则

现有核心层已经用「`Q` → `Ct`」一一对应：`QWidget→CtWidgetBase`、`QLabel→CtLabel`、`QPushButton→CtPushButton`、`QLineEdit→CtLineEdit`、`QCheckBox→CtCheckBox`、`QToolButton→CtToolButton`、`QRadioButton→CtRadioButton`、`QButtonGroup→CtButtonGroup`、`QComboBox→CtComboBox`、`QScrollBar→CtScrollBar`、`QBoxLayout→CtBoxLayout`。`tools/ui6_builder` 已有 `kind → Ct<Class>` 映射表。

### 2.2 兼容形态（已定案：A）

| 形态 | 含义 | 与 AGENTS 命名规范 | 风险 / 收益 |
|------|------|--------------------|-------------|
| **A（推荐）名称映射 + Qt 风格门面** | 核心类型仍为 `CtFoo`，另设独立可选 target `crisp_ui_compat`（`crisp::ui::compat`）提供 Qt 风格方法名/枚举名适配与 `qNameOf<CtFoo>()`、`ctClassOf<QFooName>()` 映射；编辑器展示 Qt 名、生成 `CtFoo` | 完全合规 | 满足 1:1 对应与迁移可读性；不承诺 Qt 源码级 drop-in；不链接 QtWidgets |
| **B 字面 `QFoo` 同名别名** | 在隔离命名空间 `crisp::ui::qtcompat` 中 `using QFoo = CtFoo;`（或薄 facade），使代码可写 `crisp::ui::qtcompat::QPushButton` | **需正式豁免**（所有自定义类以 `Ct` 开头） | 字面名称 1:1，最贴近「兼容层」直觉；与真实 `QPushButton` 同名易冲突；无 QObject/signal-slot/moc，不能等价于 Qt API |
| **C 仅维护映射清单** | 只提供 `widget_catalog` 与 DSL/文档层面的 1:1 对应，不写 C++ 门面 | 完全合规 | 改动最小；对旧 Qt 业务代码迁移帮助有限 |

**定案 A**：以 `CtFoo` 作为唯一实现类型，兼容层只做 Qt 风格 API 形状与元数据映射（独立 CMake target `crisp_ui_compat`，核心层零依赖）；不引入字面 `QFoo` 同名别名、不修改 `AGENTS.md` 命名规范、不链接 QtWidgets。形态 B 仅保留为未来可选扩展，当前不实施。

### 2.3 兼容边界（必须写入文档，避免误导）

- 兼容的是 **类名映射、属性/方法名形状、信号语义、DSL 描述与行为语义**；不兼容 `QObject` 继承、`signals/slots`、moc、元对象系统、`Q_PROPERTY`、`qobject_cast`。
- 信号统一由 `CtEvent<T>` 强类型语义载荷 + `bind*Handler()` 表达；Qt 信号名仅作为映射元数据（例如 `clicked` ↔ `CtClickPayload`）。
- 数据类型映射：`QString`↔`std::u16string`、`QVector/QList`↔`std::vector`、`QColor`↔`CtColor`、`QRect`↔`CtRect`、`QFont`↔`CtFont`。
- 兼容层不得链接 QtWidgets（可选 Qt 宿主测试目标除外，仅用于 O4 双跑）。

---

## 3. 现状盘点与能力缺口

### 3.1 已落地（可直接纳入 Wave 0 映射清单）

| 层 | 已有能力 |
|----|----------|
| 核心基类 | `CtWidgetBase`（对象树/几何/可见/焦点/语义 bind）、`CtWidgetState`、`CtWidgetTrace`、`CtFocusChain` |
| 绘制/样式 | `CtPainter`、`CtPaintCmd`（仅 `kFillRect` / `kDrawText`）、`CtBackingStore`、`CtPaintBackendPixelBuffer`/GDI、`CtStyle`、`CtBasicStyle`、`CtExtendedControlStyle` |
| 布局 | `CtBoxLayout`（两遍算法，vbox/hbox） |
| 控件（10 类） | `CtLabel`、`CtPushButton`、`CtLineEdit`、`CtCheckBox`（三态）、`CtToolButton`（text-only）、`CtRadioButton`、`CtButtonGroup`（非 widget 协调器）、`CtComboBox`（只读下拉）、`CtScrollBar`（thumb 拖拽） |
| 语义载荷 | `CtClickPayload`、`CtTextChangedPayload`、`CtFocusPayload`、`CtToggledPayload`、`CtScrollChangedPayload`、`CtSelectionChangedPayload`、`CtCheckStatePayload`（`CtSemanticEventSet` 尾部 append-only） |
| 声明式工具 | `tools/ui6_builder` 离线 host 工具 + 行式 `.ui` DSL（8 种 kind：`label/lineedit/checkbox/button/combobox/toolbutton/radio` + `vbox/hbox`；`scrollbar` 尚未进 DSL）；产物为审计后提交的普通 C++ 头，无构建期生成 |
| 验证基线 | O4 控件树级 Win32/Qt 宿主双跑、X11/Wayland 双跑、golden 日志与 `T` token |

### 3.2 扩到全控件前的技术缺口（前置改造）

| # | 缺口 | 影响控件 | 改造方向 |
|---|------|----------|----------|
| G1 | 绘制基元仅矩形与文本 | Slider/Dial/ProgressBar/Frame/TabBar/ItemViews | 扩展 `CtPaintCmdType`：`kDrawLine`/`kFillEllipse`/`kDrawArc`/`kDrawPolygon`/裁剪矩形；保持值语义、零分配、后端像素一致（PixelBuffer/GDI/GL） |
| G2 | 无全局输入路由钩子 | QMenu/QToolButton 菜单/QComboBox 外部点击收起/tooltip | 增加 `CtGlobalInputHook`（UI 线程单点），保留 O4 契约可判定性 |
| G3 | 无 popup / 顶层子窗口契约 | QMenu、QToolBar 溢出、QDialog、QComboBox 真弹出 | 平台层新增 `CtPlatformWindow` popup/top-level 角色与命中/焦点传递；与 W-UI5 present 链兼容 |
| G4 | 布局仅 BoxLayout，无 size policy/stretch | Grid/Form/Stacked/Splitter/ScrollArea/MainWindow | 抽象 `CtLayout`/`CtLayoutItem` + `CtSizePolicy`，统一两遍布局与脏区传播 |
| G5 | 视口裁剪与滚动容器缺失 | QAbstractScrollArea/QScrollArea/ItemViews | 内容裁剪 + 滚动偏移 + 子控件坐标变换 |
| G6 | DSL 无属性/几何/信号/连接表达 | UI 编辑器 | DSL v2 增加属性模式、信号连接、资源与多窗口描述；仍由离线工具产出审计级 C++（§6） |
| G7 | 语义事件集 append-only 约束 | 所有新控件 | 新增载荷仅追加到 `CtSemanticEventSet` 尾部，更新静态尾位断言和 O4 golden 头 |
| G8 | 字体度量仅最小集、无富文本 | 高级文本控件 | 维持纯文本；`QTextEdit`/`QTextBrowser` 仍排除；`QPlainTextEdit` 可作为纯文本多行独立裁决 |
| G9 | 高 DPI/IME/无障碍/拖放/剪贴板/QSS | 平台相关行为 | 维持 Non-Goal，映射清单标注「语义子集」 |

---

## 4. Qt Widgets → CRISP 一一对应总表

> 参照 `qtbase-everywhere-src-6.2.4/src/widgets/{widgets,kernel,layouts,itemviews,dialogs}` 公开头文件。
> 波次（按实施顺序）：**W1**=原子控件；**W0**=兼容层 + 映射清单/工具 + 布局/容器骨架；**W2**=容器/动作补齐；**W3**=ItemViews/Model-View；**W4**=对话框/顶层；**—**=排除或待裁决。
> 状态：`✅` 已落地；`⬜` 待实现；`⛔` 维持 Non-Goal。

### A 组：基础与已落地（W1，含已落地基线）

| Qt 类 | CRISP 对应类 | DSL kind | 语义事件 | 波次/状态 |
|---|---|---|---|---|
| `QWidget` | `CtWidgetBase` | `window` / 子树 | `CtMousePayload`/`CtKeyPayload`/`CtFocusPayload` | ✅ |
| `QLabel` | `CtLabel` | `label` | — | ✅ |
| `QPushButton` | `CtPushButton` | `button` | `CtClickPayload`/`CtToggledPayload` | ✅ |
| `QLineEdit` | `CtLineEdit` | `lineedit` | `CtTextChangedPayload` | ✅ |
| `QCheckBox` | `CtCheckBox` | `checkbox` | `CtToggledPayload`/`CtCheckStatePayload` | ✅ |
| `QToolButton` | `CtToolButton` | `toolbutton` | `CtClickPayload`/`CtToggledPayload` | ✅ |
| `QRadioButton` | `CtRadioButton` | `radio` | `CtToggledPayload` | ✅ |
| `QButtonGroup` | `CtButtonGroup` | `group=ident` | `CtToggledPayload` | ✅ |
| `QComboBox` | `CtComboBox` | `combobox` | `CtSelectionChangedPayload` | ✅（只读下拉；真 popup 待 W2） |
| `QScrollBar` | `CtScrollBar` | `scrollbar`（待补） | `CtScrollChangedPayload` | ✅（DSL 待补） |
| `QBoxLayout` | `CtBoxLayout` | `vbox`/`hbox` | — | ✅ |
| `QFrame` | `CtFrame` | `frame` | — | ⬜ W1 |
| `QGroupBox` | `CtGroupBox` | `groupbox` | `CtToggledPayload`（checkable） | ⬜ W1 |
| `QAbstractSlider` | `CtAbstractSlider` | `abstractslider` | `CtSliderMovedPayload`（待定义） | ⬜ W1（抽象基类） |
| `QSlider` | `CtSlider` | `slider` | 同上 + `CtValueChangedPayload` | ⬜ W1 |
| `QDial` | `CtDial` | `dial` | 同上 | ⬜ W1（依赖 G1 弧线） |
| `QProgressBar` | `CtProgressBar` | `progressbar` | 同上 | ⬜ W1 |
| `QAbstractSpinBox` | `CtAbstractSpinBox` | `abstractspinbox` | `CtValueChangedPayload` | ⬜ W1 |
| `QSpinBox` | `CtSpinBox` | `spinbox` | 同上 | ⬜ W1 |
| `QDoubleSpinBox` | `CtDoubleSpinBox` | `doublespinbox` | 同上（double） | ⬜ W1 |
| `QDateTimeEdit` | `CtDateTimeEdit` | `datetimeedit` | `CtDateTimeChangedPayload` | ⬜ W1 |
| `QDateEdit` | `CtDateEdit` | `dateedit` | 同上 | ⬜ W1 |
| `QTimeEdit` | `CtTimeEdit` | `timeedit` | 同上 | ⬜ W1 |
| `QKeySequenceEdit` | `CtKeySequenceEdit` | `keysequenceedit` | `CtKeySequenceChangedPayload` | ⬜ W1 |
| `QCommandLinkButton` | `CtCommandLinkButton` | `commandlinkbutton` | `CtClickPayload` | ⬜ W1 |
| `QLCDNumber` | `CtLcdNumber` | `lcdnumber` | — | ⬜ W1（七段绘制，依赖 G1） |
| `QRubberBand` | `CtRubberBand` | `rubberband` | — | ⬜ W1（依赖 G1） |
| `QSizeGrip` | `CtSizeGrip` | `sizegrip` | — | ⬜ W1 |
| `QFocusFrame` | `CtFocusFrame` | `focusframe` | — | ⬜ W1（低优） |

### B 组：布局、容器与动作（W0 骨架 / W2 其余）

| Qt 类 | CRISP 对应类 | DSL kind | 依赖/备注 |
|---|---|---|---|
| `QLayout` | `CtLayout` | — | 抽象基类（G4） |
| `QLayoutItem` | `CtLayoutItem` | — | 值/指针语义适配 |
| `QGridLayout` | `CtGridLayout` | `grid` | G4 |
| `QFormLayout` | `CtFormLayout` | `form` | G4 |
| `QStackedLayout` | `CtStackedLayout` | `stackedlayout` | G4 |
| `QStackedWidget` | `CtStackedWidget` | `stackedwidget` | 索引切换语义事件 |
| `QTabBar` | `CtTabBar` | `tabbar` | G1 |
| `QTabWidget` | `CtTabWidget` | `tabwidget` | 依赖 `CtTabBar` + `CtStackedWidget` |
| `QSplitter` | `CtSplitter` | `splitter` | 拖拽分隔条 + 尺寸持久 |
| `QAbstractScrollArea` | `CtAbstractScrollArea` | `abstractscrollarea` | G5 |
| `QScrollArea` | `CtScrollArea` | `scrollarea` | G5 |
| `QToolBox` | `CtToolBox` | `toolbox` | 依赖 `CtStackedWidget` |
| `QDockWidget` | `CtDockWidget` | `dockwidget` | 停靠布局，依赖 G3/G4 |
| `QMdiArea` | `CtMdiArea` | `mdiarea` | 依赖 G3 |
| `QMdiSubWindow` | `CtMdiSubWindow` | `mdisubwindow` | 依赖 G3 |
| `QMainWindow` | `CtMainWindow` | `mainwindow` | 中央区 + dock/toolbar/statusbar |
| `QStatusBar` | `CtStatusBar` | `statusbar` | — |
| `QToolBar` | `CtToolBar` | `toolbar` | 依赖 `CtAction` |
| `QMenu` | `CtMenu` | `menu` | 依赖 G2/G3 |
| `QMenuBar` | `CtMenuBar` | `menubar` | 依赖 `CtMenu` |
| `QAction` | `CtAction` | `action` | 非 widget；`triggered` ↔ `CtClickPayload` |
| `QActionGroup` | `CtActionGroup` | `actiongroup` | 互斥协调（仿 `CtButtonGroup`） |
| `QWidgetAction` | `CtWidgetAction` | `widgetaction` | 依赖 `CtAction` |
| `QDialogButtonBox` | `CtDialogButtonBox` | `dialogbuttonbox` | 标准按钮角色枚举映射到 `Ct` 常量 |
| `QSplashScreen` | `CtSplashScreen` | `splashscreen` | 依赖 G3 |

### C 组：ItemViews / Model-View（W3，需独立架构裁决）

| Qt 类 | CRISP 对应类 | 说明 |
|---|---|---|
| `QAbstractItemView` | `CtAbstractItemView` | 视图基类 + 选择模型 |
| `QListView` / `QListWidget` | `CtListView` / `CtListWidget` | 列表视图 / 便捷部件 |
| `QTableView` / `QTableWidget` | `CtTableView` / `CtTableWidget` | 表格视图 / 便捷部件 |
| `QTreeView` / `QTreeWidget` | `CtTreeView` / `CtTreeWidget` | 树视图 / 便捷部件（编辑器对象树强需求） |
| `QColumnView` | `CtColumnView` | 低优 |
| `QHeaderView` | `CtHeaderView` | 表头/排序 |
| `QAbstractItemDelegate` / `QStyledItemDelegate` / `QItemDelegate` | `CtAbstractItemDelegate` / `CtStyledItemDelegate` / `CtItemDelegate` | 绘制/编辑委托 |
| `QItemEditorFactory` | `CtItemEditorFactory` | 单元格编辑器工厂 |
| `QDataWidgetMapper` | `CtDataWidgetMapper` | 数据绑定 |
| `QFileIconProvider` | `CtFileIconProvider` | 低优 |
| `QAbstractItemModel` 等 | `CtAbstractItemModel` 等 | 模型侧不属 QWidget；可另立 `crisp::ui::model` 子命名空间 |

### D 组：对话框与顶层（W4，依赖 G3 与平台弹窗）

| Qt 类 | CRISP 对应类 | 说明 |
|---|---|---|
| `QDialog` | `CtDialog` | 模态/非模态语义（无 QEventLoop 嵌套） |
| `QMessageBox` | `CtMessageBox` | 标准按钮与图标 |
| `QInputDialog` | `CtInputDialog` | 文本/数值/列表输入 |
| `QProgressDialog` | `CtProgressDialog` | 复用 `CtProgressBar` |
| `QFileDialog` | `CtFileDialog` | 纯 C++ 文件模型，不做原生系统对话框 |
| `QColorDialog` | `CtColorDialog` | 复用 `CtColor` |
| `QFontDialog` | `CtFontDialog` | 依赖最小字体枚举，不做字体数据库 |
| `QErrorMessage` | `CtErrorMessage` | 轻量消息展示 |
| `QWizard` | `CtWizard` | 向导页栈 |

### E 组：明确不对应 / 需单独裁决（维持 Non-Goal 或延后）

| Qt 类 / 能力 | 理由 |
|---|---|
| `QTextEdit` / `QTextBrowser`（富文本） | `docs/ui/03` §1.2 明确不重写 `QTextDocument`；`QPlainTextEdit` 可作为纯文本多行单独裁决 |
| `QFontComboBox` | 需要系统字体枚举/数据库，超出最小字体度量 |
| `QToolTip` / `QWhatsThis` / `QShortcut` / `QGesture` / `QGestureRecognizer` / `QTestSupport_*` | 全局路由、手势或测试支持层；不属控件对应表 |
| `QApplication` / `QCoreApplication` | 已由 `CtEventLoop` / `CtEventSource` 生态对应 |
| QSS、IME、高 DPI、无障碍、拖放、剪贴板 | 沿用 `docs/ui/18` §1.1 Non-Goal |

---

## 5. 单一事实源：控件映射清单（编辑器契约核心）

在 `tools/ui6_builder/` 旁建立机器可读目录 `tools/ui6_builder/widget_catalog.json`（纯 ASCII、LF、无 BOM），作为运行时零依赖的离线数据：

```json
{
  "qt_class": "QPushButton",
  "ct_class": "CtPushButton",
  "dsl_kind": "button",
  "base_qt_class": "QAbstractButton",
  "category": "widget",
  "wave": "W0",
  "status": "implemented",
  "properties": [
    {"name": "text", "type": "u16string", "setter": "setText", "getter": "text"},
    {"name": "checkable", "type": "bool", "setter": "setCheckable", "getter": "isCheckable"}
  ],
  "signals": [
    {"qt_signal": "clicked", "payload": "CtClickPayload", "bind": "bindClickHandler"}
  ],
  "constraints": {"ui_thread_only": true, "no_qss": true}
}
```

- `tools/ui6_builder` 读取该清单校验 DSL kind / 属性合法性，保证工具与文档漂移可被单测捕获。
- **UI 编辑器**读取同一清单生成：控件面板（按 `category`/`wave` 分组）、属性编辑器（`properties` 决定字段类型与校验）、信号/事件面板（`signals` 决定可连接项）、名称显示（`qt_class` 展示、`ct_class` 生成）。
- 新增控件时清单与代码同 PR 提交，并加「1:1 双向唯一」一致性测试（`qt_class` ↔ `ct_class` ↔ `dsl_kind` 均不可重复或缺失）。

---

## 6. 面向 UI 编辑器的 DSL v2 与生成管线

### 6.1 管线（沿用 AGENTS 原则 6：无构建期代码生成）

```
UI 编辑器 ──(widget_catalog.json 驱动)──> .ui v2 描述（UTF-8 无 BOM / LF）
    │
    ├─ 离线 tools/ui6_builder（人工触发）──> <Name>_ui_builder.h（审计后提交的普通源码）
    ├─ 离线 catalog consistency check ──> 1:1 映射 / 属性 / 信号校验
    └─ O4 双跑 / golden 校验 ──> 行为语义与 Qt 宿主的等价证据
```

- 编辑器不直接生成 CMake 构建期源码；`.ui` 是编辑器与离线工具的唯一交换格式。
- 编辑器的实时预览渲染 CRISP 自身后端（PixelBuffer/GDI/GL）；可选并排 Qt 参考预览用于行为比对，不作为运行时依赖。

### 6.2 DSL v2 增量（相对现有 UI6/UI7 行式 DSL）

| 增量 | 说明 |
|------|------|
| 属性模式 | `id` / `checked` / `checkable` / `tristate` / `group=ident` / `items` 扩展为清单驱动的属性集（文本、范围、方向、stretch、spacing、margins、sizePolicy） |
| 信号连接 | 新增 `connect <sender>.<qt_signal> -> <receiver>.<slot>` 元数据；生成器仅产出类型安全的 `bind*Handler()` 绑定代码，不做运行期反射 |
| 容器与布局 | `grid`/`form`/`stacked`/`tab`/`splitter`/`scrollarea` 等嵌套块，保持现有「源码顺序 = 子节点顺序」确定性 |
| 多窗口/资源 | `window` 多实例与纯文本资源表；不做 QSS、不做二进制资源编译器 |
| 确定性 | 沿用 quote-aware 注释剥离、空白归一化与稳定排序，同一输入字节一致产出 |

---

## 7. 波次路线与门禁（已定顺序：W1 → W0 → W2 → W3 → W4）

| 顺序 | 波次 | 交付内容 | 前置/依赖 | 编辑器价值 |
|------|------|----------|-----------|------------|
| 1 | **W1 原子控件** | §4 A 组全部 `⬜` 控件（18 类）+ G1 绘制基元扩展 + 新语义载荷 append-only + DSL 补齐对应 kind（含 `scrollbar`）；本波不引入兼容门面与 catalog | `03`/`10`/`18` 裁决覆盖说明已完成 | 完成全部原子控件、数值/进度/日期/按键编辑能力 |
| 2 | **W0 兼容层与骨架** | 形态 A 的 `crisp_ui_compat` 门面 + `widget_catalog.json` + 1:1 一致性测试 + DSL v2 与清单驱动生成器 + B 组布局/容器骨架（`CtLayout`/`CtGridLayout`/`CtFormLayout`/`CtStackedLayout`/`CtStackedWidget`/`CtTabBar`/`CtTabWidget`/`CtSplitter`/`CtScrollArea`，含 G4/G5 基础） | W1 | 编辑器可据清单生成面板/属性/信号，并具备布局与容器骨架 |
| 3 | **W2 容器/动作补齐** | §4 B 组其余（MainWindow/ToolBar/Menu/MenuBar/Action/ActionGroup/Dock/Mdi/ToolBox/StatusBar/DialogButtonBox/Splash）+ G2 全局输入路由 + G3 popup/top-level | W0、平台层契约 | 编辑器主窗口、菜单、工具条与停靠 |
| 4 | **W3 ItemViews** | §4 C 组 + 独立 model/selection/delegate 架构文档与裁决 | W2 | 编辑器对象树、属性表、项目列表 |
| 5 | **W4 对话框** | §4 D 组 + 平台顶层/模态语义 | W2/W3 | 编辑器设置/关于/文件对话框 |

**W1 实施清单（建议子波拆分，避免一次过大）**：① G1 `CtPaintCmdType` 扩展（line/ellipse/arc/polygon/clip）+ 三后端像素一致；② 新语义载荷 append-only 与 `CtSemanticEventSet` 尾位断言更新；③ A 组按依赖分批（`Frame/GroupBox` → `AbstractSlider/Slider/ProgressBar` → `AbstractSpinBox/SpinBox/DoubleSpinBox` → `Dial/LcdNumber/RubberBand/SizeGrip/FocusFrame` → `DateTimeEdit/DateEdit/TimeEdit/KeySequenceEdit/CommandLinkButton`）；④ 每批补齐单测、DSL kind、O4 双跑与 golden。

**每波门禁（沿用既有流程）**：架构规范文档 → 编码 → 代码审计（无 `[MUST]`）→ 设计一致性审查 → 手写 test double 单测 + DSL golden + 1:1 清单一致性 + O4 双跑扩展 → `CI/Quality/Portable` 全绿（新豁免须显式登记）→ `DEPLOYED_OK`。不跨波批量合并，不绕过 pre-commit / hook。

---

## 8. 已定决策记录（rev.1）

1. **兼容层形态 = A**：核心类型 `CtFoo` 1:1 对应 Qt `QFoo`，独立可选 `crisp_ui_compat`（`crisp::ui::compat`）提供 Qt 风格方法/名称映射与元数据；不引入字面 `QFoo` 别名，不改 `AGENTS.md`，不链接 QtWidgets。
2. **范围边界**：正式逐波解除高级容器、ItemViews、菜单/工具栏/状态栏、对话框的 Non-Goal；QSS、富文本（QTextDocument）、高 DPI、IME、无障碍、拖放、剪贴板、tooltip 继续排除；已同步在 `docs/ui/03` §1.2、`docs/ui/10` §1.1、`docs/ui/18` §1.1 追加裁决覆盖说明（保留历史原文）。
3. **实施顺序**：先补完 W1 全部原子控件，再做 W0 兼容层与布局/容器骨架，随后 W2→W3→W4；UI 编辑器计划安排在 W0 之后对接 `widget_catalog.json` 与 DSL v2。
