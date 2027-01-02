# W1 原子控件与绘制基元扩展架构规范（UI8，crisp::ui）

> 版本：**rev.3**（rev.0/rev.1 REJECT → rev.2 CONDITIONAL → rev.3 PASS，READY_FOR_IMPLEMENTATION）
> 权威前置：`AGENTS.md` 六原则与命名规范；`docs/ui/19-qt-widget-compat-plan.md` rev.1 §3.2/§4 A 组/§7；`docs/ui/05-ui2-architecture.md` §3.3/§4.1/§4.2；`docs/ui/09-ui3-o4-dual-run.md` §2/§4；`docs/ui/11-rhi-architecture.md` §5.2/RHI-D7；`docs/ui/18-ui7-basic-widgets-architecture.md` §1.1/§3/D8；`docs/ui/10-ui6-architecture.md` §3.5。
> 范围：仅核心层 `crisp::ui` 增量（绘制基元 + A 组 18 个原子控件 + 语义载荷 + DSL kind + 对应单测/golden/O4 双跑扩展）；**不做**兼容门面、`widget_catalog.json`、布局/容器骨架、平台层改动（均在 W0 及之后）。
> 口径：Qt Widgets 行为语义与 API 形状对齐，类名按 `Q→Ct` 1:1 对应；不复制 Qt 实现，不链接 QtWidgets，不使用 moc/构建期代码生成。

### 审查闭合表（rev.0/rev.1 → rev.2）

| 轮次/项 | 问题 | rev.2 闭合 |
|---------|------|------------|
| r0 P1-1 | 新增命令缺逐命令裁剪 | §2.1 `CtPaintCmd::clip`，5 类命令统一填充 `bbox ∩ 当前 clip ∩ surface`，三后端 `clip ∩ surface` 再裁 |
| r0 P1-2 | `end()`/三后端兜底误绘、arc damage 冲突 | §2.2 显式 damage 表、§2.3 三后端全量 switch（未知值 debug assert + 跳过），damage 取 `cmd.clip` |
| r0 P1-3 | O4 golden 不可实现 | §5.2 W1-b 固定 19 行 golden、objectId 10–13/几何/root、强持有、token 格式、三平台 comparator 同步 |
| r0/r1 P2 | 光栅器签名/算法、RHI 段上限、G1 偏差、append-only、事件对齐、确定性规则、FocusFrame 来源 | §2.3、§3、§4/§4.1、§6 偏差 #7 全部定稿 |
| r0 P3 | 常量签名、栈深、命名、kindType、单测 | §4 `paint(...) const` + static `create()`；§2.1 栈深；§2.3 `CtPaintRaster`；§5.1/§5.3 |
| r1 P1-1 | `kFillEllipse` 误用 `cmd.clip` 覆盖 `cmd.rect` | §2.2 拆分：仅 `kFillRect` 令 `cmd.rect = cmd.clip`；`kFillEllipse` 与 `kDrawArc` 保留平移后 `cmd.rect`，damage/后端裁剪用 `cmd.clip` |
| r1 P1-2 | 椭圆扫描线公式数学错误与退化矩形除零 | §2.3 精确整数判据 `dx²h² + dy²w² ≤ w²h²`、行半宽 `isqrt(w²(h²-dy²))/h`、退化 `w<2||h<2` 丢弃 |
| r1 P2-1 | RHI 超限拒绝违背 RHI-D7 分段上传 | §2.3 保留自动分段上传，仅对单命令估算 quad 数设上界并拒绝该命令记 `kDegraded` |
| r1 P2-2 | O4 依赖未指定的默认值与命中框 | §4.1 `CtSlider` 默认 0..100 + 轨道点击绕过步进；§4 `CtGroupBox` checkable 指示框与命中共用 `CtRect{4,4,16,16}` |
| r1 P2-3 | 弧负跨度/三角求值确定性 | §2.3 负跨度 -1 步进、Q16.16 定点正弦查表（离线生成并提交），端点去重 |
| r1 P2-4 | 日期进位/浮点文本未定稿 | §4.1 年月进位与短月收敛表、`%.*f` C-locale 固定格式与 ASCII 解析 |
| r1 P3 | 三后端 switch 明示、`cmd.clip` 定义、`variant_size`、UI2 注记 | §2.1/§2.3/§3/§6 偏差 #8 逐条落地 |
| r2 P2/P3 | 四参 `clipRect` 与 `clipSet`、公共 quad 预算准入、弧定点取整与 W1-d 门禁、`kGroupBoxIndicatorRect`、C locale/日期边界 | §2.2/§2.3 公共 `estimateQuadCount` + `CtPainter` 记录期拒绝、§4/§4.1/§5.2；终审 PASS |

---

## 1. 交付清单与子波拆分

| 子波 | 内容 | 出口 |
|------|------|------|
| **W1-a 绘制基元** | `CtPaintCmdType` 扩展 `kDrawLine`/`kFillEllipse`；`CtPaintCmd::clip`；核心共享整数光栅器；PixelBuffer / RHI / GDI 三后端显式分派；`CtPainter` 记录期变换+裁剪+damage；单测与后端一致性；`docs/ui/05` §4.1 UI8 增量注记 | `DEPLOYED_OK` |
| **W1-b 数值与进度** | `CtValueChangedPayload` append-only；`CtFrame`、`CtGroupBox`、`CtAbstractSlider`、`CtSlider`、`CtProgressBar`（含 DSL kind + 单测 + O4 19 行 golden） | `DEPLOYED_OK` |
| **W1-c SpinBox** | `CtDoubleValueChangedPayload`；`CtAbstractSpinBox`、`CtSpinBox`、`CtDoubleSpinBox` | `DEPLOYED_OK` |
| **W1-d 特殊展示** | `kDrawArc` 基元；`CtDial`、`CtLcdNumber`、`CtRubberBand`、`CtSizeGrip`、`CtFocusFrame` | `DEPLOYED_OK` |
| **W1-e 文本/按键控件** | `CtDateTimeChangedPayload`、`CtSliderMovedPayload`、`CtKeySequenceChangedPayload`；`CtDateTimeEdit`、`CtDateEdit`、`CtTimeEdit`、`CtKeySequenceEdit`、`CtCommandLinkButton`；DSL/O4/golden 全量同步 | `DEPLOYED_OK` |

> 每子波独立走「编码 → 代码审计 → 设计审查 → 测试 → CI/Quality/Portable」门禁；`kDrawArc` 仅在 W1-d 随 `CtDial` 引入。

---

## 2. G1 绘制基元扩展（W1-a 定稿）

### 2.1 命令格式（POD、零堆分配、逐命令裁剪）

`CtPaintCmd` 保持 POD 值语义，`u16string_view` 仅引用调用方存储；**未使用字段一律零初始化**（`CtPaintCmd cmd{};`）。新增字段：

| 字段 | 用途 |
|------|------|
| `bool hasClip = false` | 区分「无显式裁剪」（`CtPainter` 记录命令恒为 `true`；`false` 仅历史/测试 raw batch）与「空裁剪」（`hasClip=true` 且 `clip` 为空 → 不落像素） |
| `CtRect clip` | 命令包围盒 ∩ 当前 `clip()` ∩ surface（设备坐标）；5 类命令均填充；后端必须 `cmd.clip ∩ surface` 再裁 |
| `CtPoint end` | `kDrawLine` 终点（`origin` 为起点） |
| `int thickness = 1` | `kDrawLine` / `kDrawArc` 线宽（≤0 按 1 处理） |
| `int angleStart = 0` / `int angleSpan = 0` | `kDrawArc` 起角/跨度，1/16 度（y 向下顺时针为正） |

枚举 append-only（0/1 不变）：`kDrawLine = 2`、`kFillEllipse = 3`、`kDrawArc = 4`（W1-d）。

> **栈深警告更新**：新增 36 字节/命令使 `m_cmds[kMaxPaintCmds]`（8192）由约 0.5 MB 增至约 0.8 MB；同步更新 `src/ui/ct_painter.h` 与 `docs/ui/05-ui2-architecture.md` §4.1 的栈深警告（`CtPainter` 必须堆分配或作为窗口成员，不得深栈局部构造）。W1-a 在 `docs/ui/05` §4.1 以「UI8 经审查的增量注记」形式记录 `CtPaintCmd::clip` 及枚举扩展，不静默改写 UI2 权威正文。

### 2.2 CtPainter 契约与显式 damage 分派

```cpp
void drawLine(const CtPoint& p1, const CtPoint& p2, const CtColor& color,
              int thickness = 1) noexcept;
void fillEllipse(const CtRect& rect, const CtColor& color) noexcept;
void drawArc(const CtRect& rect, int angleStart, int angleSpan,
             const CtColor& color, int thickness = 1) noexcept; // W1-d
```

- 记录期顺序：`translated()` → 取包围盒 → 使用共享助手 `CtPaintRaster::clipRect(box, surface, clipSet, currentClip)` 求 `cmd.clip`（`clipSet=false` 时仅与 surface 相交；`clipSet=true` 且 `clip(empty)` 时为空，保留 UI2 §4.1/§14 的空裁剪语义）；空则丢弃。`CtPainter` 记录的每条命令置 `cmd.hasClip = true`；`hasClip=false` 仅用于历史/测试直接构造的 raw batch，此时三后端使用 `cmd.rect ∩ surface` 或整表面，避免把“无显式 clip”与“空 clip”混淆。
- **仅 `kFillRect`** 令 `cmd.rect = cmd.clip`（原生语义为矩形填充）；**`kFillEllipse` 与 `kDrawArc`** 保留平移后的完整 `cmd.rect`，后端按 `cmd.clip` 裁行段/像素；**`kDrawLine`** 保留平移后端点 `origin/end`（裁剪不改变斜率）。
- `kDrawArc` 的 `cmd.clip` = 外接矩形外扩 `thickness` 后与当前 clip/表面的交集。

`end()` damage 显式分派（**禁止 `else` 兜底**；未知枚举 debug assert + 跳过）：

| type | damage |
|------|--------|
| `kFillRect` | `cmd.rect`（已裁剪） |
| `kDrawText` | `cmd.clip`（固定字模 `size*8 x 16` 包围盒 ∩ clip ∩ surface） |
| `kDrawLine` | `cmd.clip`（已含 thickness 外扩并 clamp 表面） |
| `kFillEllipse` | `cmd.clip`（几何仍由 `cmd.rect` 决定） |
| `kDrawArc` | `cmd.clip`（含 thickness 外扩，保证 RHI scissor 不裁掉描边） |

`damage` ⊇ 实际落像素范围；`save()/restore()/translate()/clip()/kMaxPaintCmds/overflowed()` 语义不变。所有绘制均为不透明纯色覆盖（无混合、无抗锯齿）。`CtPaintState::tx/ty` 改为 `std::int64_t` 并以 64 位饱和累加，`translated()` 用 int64 计算后 clamp 到 int 坐标范围，杜绝连续 `translate()` 或极端坐标下的有符号溢出 UB；超 `INT_MAX` 的线包围盒内移近端并保留右/下边界。

### 2.3 共享光栅器与三后端执行

`src/ui/ct_paint_raster.h`：`namespace crisp::ui::detail { struct CtPaintRaster { ... }; }`，全部为头文件内模板/内联函数（零 `std::function`、零堆分配、英文 Doxygen 注释、每函数 ≤ 60 行）：

```cpp
static CtRect clipRect(const CtRect& box, const CtRect& surface,
                       bool clipSet, const CtRect& clip) noexcept;
template <typename Emit> static void forEachLinePixel(
    CtPoint p1, CtPoint p2, int thickness, Emit&& emit);
template <typename Emit> static void forEachEllipseSpan(
    const CtRect& rect, Emit&& emit);
template <typename Emit> static void forEachArcPixel(
    const CtRect& rect, int angleStart16, int angleSpan16,
    int thickness, Emit&& emit); // W1-d
static bool clipSpan(std::int64_t y, std::int64_t& x0, std::int64_t& x1,
                     const CtRect& surface, const CtRect& cmdClip,
                     bool hasClip) noexcept;
static bool clipPixel(int& x, int& y,
                      const CtRect& surface, const CtRect& cmdClip,
                      bool hasClip) noexcept;
```

`clipSpan`/`clipPixel` 是 PixelBuffer 与 RHI 共用的唯一裁剪助手，杜绝两后端像素漂移；`hasClip` 显式区分“无显式裁剪”与“空裁剪（不落像素）”。所有矩形边界与 Bresenham 误差项以 `int64_t` 运算并做饱和/clamp，杜绝极端坐标下的有符号整数溢出 UB；`forEachEllipseSpan` 在 `w*h > 3037000499` 时丢弃，保证 `w^2*(h^2-dy^2)` 不越 `int64_t`。

- **线**：整数 Bresenham（首尾包含）；每中心点以方帽 `[x - t/2, x - t/2 + t) × [y - t/2, y - t/2 + t)` 落像素（`t≥1`，偶数宽偏左上）。
- **椭圆（精确整数判据）**：`w = rect.width`、`h = rect.height`，`w < 2 || h < 2` 丢弃（避免除零）；像素中心 `(x+0.5, y+0.5)` 相对中心 `(rect.x + w/2, rect.y + h/2)` 的倍半像素坐标 `dx = 2*x + 1 - (2*rect.x + w)`、`dy = 2*y + 1 - (2*rect.y + h)`；落像素当且仅当 `dx² h² + dy² w² ≤ w² h²`（`int64` 无溢出，控件尺寸远小于 4096 px）。行段按整数下取整 `half = isqrt(w² (h² - dy²)) / h`，`xLeft = rect.x + (w - half)/2`、`xRightExclusive = rect.x + (w + half + 1)/2`，再经 `clipSpan` 裁剪；`isqrt` 为整数平方根下取整（整数 Newton 迭代，64 位）。
- **弧（W1-d）**：`angleStart16` 可正可负，正跨度 +1 步进、负跨度 -1 步进（1/16 度）；任意角度先归一 `((a % 5760) + 5760) % 5760`，`|span16| ≥ 5760` 视作整圆，`span16 == 0` 画单点；角度→椭圆点采用离线生成并审计提交的 Q16.16 定点正弦表 `kSin16[1441]`（0–90°、1/16 度步长，每表项 `round(32768 * sin(k*π/5760))`，half away from zero），`cos(a)=sin(1440 - a)`，按象限取符号；椭圆点 `x = rect.x + rect.width/2 ± (rx * |cos16| + 32768) / 65536`、`y` 同理（整数 half away from zero，中心约定 `rect.x + rect.width/2`、`rect.y + rect.height/2`），**不用 `<cmath>` 三角函数**（跨平台 libm 一致）；连续重复点去重，端点包含。

**公共命令预算准入（保证 PixelBuffer/RHI 逐像素一致）**：`CtPaintRaster::estimateQuadCount(cmd)` 估算单命令像素/行段 quad 数，上界 `kMaxQuadsPerCommand = 16384`；`CtPainter` 在记录期拒绝超限几何命令（不写入命令缓冲、不纳入 damage，`overflowed()` 置位），因此两后端看到完全相同的命令集。**三后端统一命令分派**（显式覆盖 5 个枚举值，禁止 `else` 兜底，未知值 debug assert + 跳过）：

| 后端 | 策略 |
|------|------|
| PixelBuffer | `CtPaintRaster` + `clipSpan`/`clipPixel`，写 RGBA8888，严格 `cmd.clip ∩ surface` |
| RHI (`CtRhiPaintBackend`) | 复用 `CtPaintRaster` 行段/像素结果生成实心 quad 送 `m_solidPipeline`，与 PixelBuffer 逐像素一致；**保留 `docs/ui/11` §5.2/RHI-D7 的自动分段上传**（`appendQuad()` 满 65536 顶点即 `flushBatch()`），不因整帧总量拒绝帧；几何命令在光栅层按 `cmd.clip ∩ surface` 裁剪，字形路径对 `hasClip=true` 的文本以 `cmd.clip ∩ surface` 作为该批次 scissor（切批键扩展为 `(pipeline, texture, scissor)`，见 §6 偏差 #10） |
| GDI (`CtPaintBackendGDI`) | `CreatePen/MoveToEx/LineTo`、`Ellipse`、弧折线近似；仅做命令冒烟与几何等价，不承诺逐像素相同 |

---

## 3. 语义载荷（append-only）

`CtSemanticEventSet`（`src/ui/ct_dispatcher_registry.h`）尾部追加 slot 7–11；**既有 slot 0–6 与尾位断言（含 slot 6 `CtCheckStatePayload`）不得移动**，新增 slot 7–11 断言与 `std::variant_size_v<CtSemanticEventSet::any_type> == 12`：

| slot | 载荷（全部 `CRISP_EVENT_TYPE`，ASCII 事件名） | 字段 | 对应 Qt 信号 |
|------|-----------------------------------------------|------|--------------|
| 7 | `CtValueChangedPayload` `"UiValueChanged"` | `int value` | `valueChanged(int)` |
| 8 | `CtDoubleValueChangedPayload` `"UiDoubleValueChanged"` | `double value` | `valueChanged(double)` |
| 9 | `CtSliderMovedPayload` `"UiSliderMoved"` | `int value` | `sliderMoved(int)` |
| 10 | `CtDateTimeChangedPayload` `"UiDateTimeChanged"` | `CtDateTimeParts parts`（int 年/月/日/时/分/秒纯值） | `dateTimeChanged` 等 |
| 11 | `CtKeySequenceChangedPayload` `"UiKeySequenceChanged"` | `std::u16string sequence` | `keySequenceChanged` |

- `CtWidgetBase` 增对应 `bind*Handler()` 便捷方法，发射仍经 `CtDispatcher<CtSemanticEventSet>`，保持弱接收者与 RAII token 契约。
- **冷路径分配登记**：slot 11 的 `std::u16string` 在 `emitSemantic` 拷贝时分配；仅按键序列编辑（冷路径）使用，不进入鼠标移动/定时器热路径。

---

## 4. A 组原子控件契约（18 类）

通用约束：具体控件派生 `CtWidgetBase`（抽象基类除外），提供 static `create()` 工厂（抽象基类不暴露 `create()`），`CtThreadAffinity` UI 线程亲和，`void paint(CtPainter&, const CtRect&) const`（与既有控件签名一致，非虚，沿用 UI7 D4 约束），`sizeHint(CtPaintBackend&) const noexcept`，输入经受控 `onMouseInput`/`onKeyInput` 钩子，状态显式枚举，不使用全局输入钩子。

| Qt 类 / Ct 类 | 核心状态与行为 | 绘制基元 | 语义事件 | DSL kind / 关键属性 |
|---------------|----------------|----------|----------|---------------------|
| `QFrame` / `CtFrame` | `CtFrameShape`（kNoFrame/kBox/kPanel/kHLine/kVLine）+ lineWidth | `fillRect`/`drawLine` | — | `frame`：`shape`/`lineWidth` |
| `QGroupBox` / `CtGroupBox` | 标题 + 可选 checkable；指示框与命中区共用 `constexpr CtRect kGroupBoxIndicatorRect{4,4,16,16}`（widget-local，paint/hit-test/golden 单点真源） | `fillRect`/`drawText`/`drawLine` | `CtToggledPayload` | `groupbox`：`title`/`checkable`/`checked` |
| `QAbstractSlider` / `CtAbstractSlider` | `minimum`/`maximum`/`singleStep`/`pageStep`/`value`/`orientation`；clamp + 步进确定性 | 抽象 | `CtSliderMovedPayload`/`CtValueChangedPayload` | `abstractslider` |
| `QSlider` / `CtSlider` | 轨道点击（绕过步进量化）+ thumb 拖拽；tick 标记（无标签） | `fillRect`/`drawLine` | 同上 | `slider`：`value`/`min`/`max`/`orientation` |
| `QProgressBar` / `CtProgressBar` | `minimum`/`maximum`/`value` + 百分比文本；无动画/无 busy 动画 | `fillRect`/`drawText` | `CtValueChangedPayload` | `progressbar`：`value`/`min`/`max`/`textVisible` |
| `QAbstractSpinBox` / `CtAbstractSpinBox` | 单行文本 + 上下按钮步进 + Up/Down；校验由子类定 | `fillRect`/`drawText` | `CtTextChangedPayload`/`CtValueChangedPayload` | `abstractspinbox` |
| `QSpinBox` / `CtSpinBox` | 整数范围 + `stepBy()` + 十进制文本往返 | 同上 | `CtValueChangedPayload` | `spinbox`：`value`/`min`/`max`/`step` |
| `QDoubleSpinBox` / `CtDoubleSpinBox` | `double` 范围 + `decimals` + 固定格式显示/解析 | 同上 | `CtDoubleValueChangedPayload` | `doublespinbox`：`decimals` 等 |
| `QDial` / `CtDial` | 圆形刻度 + 指针；整数值映射 1/16 度弧 | `kDrawArc`/`drawLine`/`fillEllipse` | `CtValueChangedPayload`/`CtSliderMovedPayload` | `dial` |
| `QLCDNumber` / `CtLcdNumber` | 非负整数七段显示，固定宽度，无科学计数法 | `fillRect` | — | `lcdnumber`：`digits` |
| `QRubberBand` / `CtRubberBand` | 矩形/线形选择框（kRectangle/kLine） | `drawLine`/`fillRect` | — | `rubberband`：`shape` |
| `QSizeGrip` / `CtSizeGrip` | 右下角三角视觉；不驱动窗口几何 | `drawLine` | — | `sizegrip` |
| `QFocusFrame` / `CtFocusFrame` | `setTarget(std::weak_ptr<CtWidgetBase>)` 显式注入被跟踪控件；owner 在焦点/几何变化时调用 `update()`；不截获输入 | `drawLine` | — | `focusframe` |
| `QDateTimeEdit` / `CtDateTimeEdit` | 年/月/日/时/分/秒字段编辑（纯 Gregorian） | `fillRect`/`drawText` | `CtDateTimeChangedPayload` | `datetimeedit` |
| `QDateEdit` / `CtDateEdit` | 仅日期（派生 `CtDateTimeEdit`） | 同上 | 同上 | `dateedit` |
| `QTimeEdit` / `CtTimeEdit` | 仅时间（派生 `CtDateTimeEdit`） | 同上 | 同上 | `timeedit` |
| `QKeySequenceEdit` / `CtKeySequenceEdit` | 最多 4 个组合键显示与清空；不注册全局快捷键 | `fillRect`/`drawText` | `CtKeySequenceChangedPayload` | `keysequenceedit` |
| `QCommandLinkButton` / `CtCommandLinkButton` | 描述文字 + 箭头视觉；点击语义 | `fillRect`/`drawText`/`drawLine` | `CtClickPayload` | `commandlinkbutton`：`description` |

### 4.1 确定性行为规则（mode-agnostic 双跑可比）

| 控件 | 规则 |
|------|------|
| `CtSpinBox` | 非法文本（非十进制/越界）拒绝提交并保留最后有效值；`stepBy` 饱和 clamp |
| `CtDoubleSpinBox` | `decimals ∈ [0,6]`，`std::round(value * 10^decimals) / 10^decimals`（half away from zero）、拒绝 NaN/Inf；显示固定 `decimals` 位 ASCII 文本（`std::snprintf("%.*f", decimals, value)`，C locale，不依赖运行 locale）；解析仅接受 `[+-]?[0-9]+(\.[0-9]+)?` ASCII，同样以 C locale 纯整数累加十进制位（不调用 locale 相关 `strtod`） |
| `CtDateTimeEdit` | Gregorian 年 `[1900, 2100]`，标准闰年；月增：`12→1` 且年+1，月减：`1→12` 且年-1，年越界则 clamp 到 `[1900,2100]`；字段增减后 `day` 收敛到 `monthDays(year, month)`（如 3/31 减月 → 2/28 或 2/29）；时 0–23、分/秒 0–59 自然进位（23→0 进位到次日并沿用月/年进位），上界 `2100-12-31 23:59:59` 再增则 saturate clamp（不回绕 1900） |
| `CtSlider` | 默认 `minimum=0, maximum=100`，`singleStep=1, pageStep=10`；轨道点击 `trackInset=8`、`trackW=width-16`（`width>16`），`value = min + round((x - trackInset)*(max-min)/trackW)`（half away from zero，**绕过 `singleStep/pageStep` 量化**），clamp 到 `[min,max]` |
| `CtKeySequenceEdit` | 最多 4 个组合键；payload 编码为 ASCII 键名 + `'+'` 连接（如 `"Ctrl+A"`），空序列为空串；不记录原始平台扫描码 |

---

## 5. DSL、生成器与 O4 双跑同步

### 5.1 DSL / 生成器

- `tools/ui6_builder/ui6_builder.cpp` 的 `kindType()` 新增映射（含既有 `scrollbar`）：`scrollbar→CtScrollBar`、`frame→CtFrame`、`groupbox→CtGroupBox`、`abstractslider→CtAbstractSlider`、`slider→CtSlider`、`progressbar→CtProgressBar`、`abstractspinbox→CtAbstractSpinBox`、`spinbox→CtSpinBox`、`doublespinbox→CtDoubleSpinBox`、`dial→CtDial`、`lcdnumber→CtLcdNumber`、`rubberband→CtRubberBand`、`sizegrip→CtSizeGrip`、`focusframe→CtFocusFrame`、`datetimeedit→CtDateTimeEdit`、`dateedit→CtDateEdit`、`timeedit→CtTimeEdit`、`keysequenceedit→CtKeySequenceEdit`、`commandlinkbutton→CtCommandLinkButton`。
- 属性按控件白名单解析（W0 再迁至 `widget_catalog.json`）：`text`、`title`、`description`、`value`、`min`、`max`、`step`、`singleStep`、`pageStep`、`orientation`、`checkable`、`checked`、`tristate`、`decimals`、`digits`、`shape`、`lineWidth`、`textVisible`、`group=ident`；未知属性/重复 id 报错。
- 仍是离线 host 工具，quote-aware 归一化、确定性生成与「生成头为普通源码提交」不变；`GoldenDialog.ui`/生成头与各子波新 golden 同步。

### 5.2 O4 双跑 token、固定序列与完整 golden

保留既有 `C/E/F/T` 与现有 15 行 golden（root `300x220`、objectId 3–9），追加 mode-agnostic token：

| token | 格式 | 载荷 |
|-------|------|------|
| `V` | `V <objectId> <int>` | `CtValueChangedPayload` |
| `D` | `D <objectId> <16-hex>` | `CtDoubleValueChangedPayload`：IEEE-754 binary64 位模式大端 16 位小写十六进制；`-0.0` 归一为 `+0.0`，NaN/Inf 拒绝 |
| `M` | `M <objectId> <int>` | `CtSliderMovedPayload`（仅拖拽；点击序列不发） |
| `A` | `A <objectId> <yyyy-mm-ddThh:mm:ss>` | `CtDateTimeChangedPayload`（固定 19 字符 ASCII，无时区） |
| `K` | `K <objectId> <count>` | `CtKeySequenceChangedPayload`（只记组合键数量，避免平台键名文本差异） |

**W1-b 固定追加步序与完整 golden（19 行）**：新控件按创建顺序获得 objectId 10 `CtFrame`(10,170,80,30)、11 `CtGroupBox`(100,170,120,30)、12 `CtSlider`(10,200,80,16)、13 `CtProgressBar`(100,200,120,16)，root 尺寸保持 `300x220`；模型强持有 4 个控件与 4 个 `CtHandlerToken`（O4 §3.3 强持有，防 RAII 注销）。

1. 既有 15 行（步骤 1–8）不变；
2. 步骤 9：鼠标 press+release 于 `(50, 205)` root-local → slider widget-local `(40, 5)` → `V 12 50`（默认 0..100，`round((40-8)*100/64)=50`）；
3. 步骤 10：鼠标 press+release 于 `(20, 205)` → widget-local `(10, 5)` → `V 12 3`（`round((10-8)*100/64)=3`）；
4. 步骤 11：progressBar `setValue(75)`（两后端驱动代码相同）→ `V 13 75`；
5. 步骤 12：鼠标 press+release 于 `(110, 180)` root-local → groupBox widget-local `(10, 10)`，命中 `kGroupBoxIndicatorRect` → `T 11 2`（checkable 勾选 → Checked 映射 2）。

最终 golden = 既有 15 行 + `V 12 50` / `V 12 3` / `V 13 75` / `T 11 2`（共 19 行）。同步清单：`tests/ui/compare_ui_dual.cmake`、`compare_ui_x11.cmake`、`compare_ui_wayland.cmake` 的 19 行 golden 与空文件 FATAL 检查；`docs/ui/09 §2/§4` 追加同样 4 行与 token 说明。后续 **W1-c/W1-d/W1-e** 每一子波按同样粒度给出固定步序、objectId 分配、强持有 token 与完整 golden，并同步三平台 comparator 后才可合入。

### 5.3 单测清单（手写 test double，禁止 mock 框架）

- `tests/ui/test_ct_paint_raster.cpp`（新）：line 端点/线宽方帽归属、ellipse 精确整数判据与对称行段、arc 负跨度/整圆/定点表边界；PixelBuffer 逐像素 golden；RHI 分段与单命令上界零分配断言。
- `tests/ui/test_ct_painter.cpp` 扩展：`cmd.clip` 记录期裁剪、damage ⊇ 落像素范围、未知枚举拒绝、overflow/stack 语义不变。
- 各控件单测：状态机与 clamp、输入路由、语义事件顺序与 RAII token、sizeHint、`paint` 命令类型/数量、热路径零分配、`CtTrace` 相位配对；DSL golden 与 O4 双跑按 §5.2 同步。

---

## 6. 偏差登记与 Non-Goals

| # | 项 | 裁决 |
|---|----|------|
| 1 | QSS / 富文本 / 高 DPI / IME / 无障碍 / 拖放 / 剪贴板 / tooltip | 继续维持 Non-Goal（`docs/ui/19` rev.1 §1.2） |
| 2 | `CtDial` 角度与 `wrapping` | W1-d 首版不做 `wrapping`/浮点刻度标签，整数角度确定性映射 |
| 3 | `CtDateTimeEdit` 本地化/时区 | 仅纯 Gregorian 字段，不做 locale/timezone |
| 4 | `CtKeySequenceEdit` 全局快捷键 | 不接入全局输入钩子，仅编辑与显示 |
| 5 | `CtSizeGrip` 窗口 resize | 仅视觉件，不驱动平台窗口几何 |
| 6 | GDI 与软件光栅逐像素一致 | 仅 PixelBuffer 与 RHI 要求逐像素一致；GDI 做命令冒烟与几何等价 |
| 7 | 与 `docs/ui/19` §3.2 G1 清单的范围裁减 | 首版实现 `kDrawLine`/`kFillEllipse`/`kDrawArc`（W1-d）与记录期 `cmd.clip`，不做 `kDrawPolygon` 与独立 `kSetClip` 命令；clip 沿用既有 painter 状态；后端名单以 PixelBuffer/RHI/GDI 为主（GL 经 RHI 覆盖），逐像素一致口径按偏差 #6；登记为 W1 范围裁减，后续如 ItemViews 需要多边形再独立扩展 |
| 8 | `docs/ui/05` §4.1 UI2 权威接口 | W1-a 以「UI8 经审查的增量注记」追加 `CtPaintCmd::clip` 与枚举 2/3（W1-d 追加 4）及栈深更新，不静默改写 UI2 原始正文 |
| 9 | `CtProgressBar` 语义事件 | 只发 `CtValueChangedPayload`（`docs/ui/19` A 组「同上」承接上一行 `CtAbstractSlider` 的双载荷）；进度条无拖拽，故不发 `CtSliderMovedPayload` |
| 11 | 对 `docs/ui/09` §2 输入流与 `docs/ui/10` §3.5 U6-D3 属性面的覆盖 | UI8 W1-b 将 `CtDualInput` 从纯 mapper 输入变体扩展为含 mode-agnostic 模型步骤 `CtDualStep`（固定步序 11 的 `setValue(75)`，两后端同一位置入队，不经 mapper 交叉验证），并在 `docs/ui/09` §2 步骤 11 明确登记；同时逐波扩展离线 DSL 的 `kindType()` 映射与 `key=value` 属性白名单（`docs/ui/10` §3.5 UI8 增量注记）。二者均为经审查的显式覆盖，不静默改写历史正文 |
| 10 | 对 `docs/ui/11` §5.3 / RHI-D4 / RHI-D19「整帧单一 scissor、切批键 `(管线, 纹理)`」的覆盖 | UI8 W1-a 为 `CtPaintCmd` 增加 `hasClip`/`clip`，§2.1 要求三后端按 `cmd.clip ∩ surface` 再裁；RHI 几何在光栅层裁剪（切批键不变），字形路径则按 `cmd.clip ∩ surface` 设置逐命令 scissor，并将 glyph 切批键扩展为 `(管线, 纹理, scissor)`，空 clip 文本计 `glyphsSkipped` 并跳过；RHI1a 自动分段上传与 G1 像素一致性不变。登记为 UI8 对 UI11 上述条款的显式覆盖，`docs/ui/11` §5.3 追加对应增量注记 |

---

## 7. 门禁

每个子波：架构条款对齐 → 编码（`src/ui`、`src/rhi`、`tools/ui6_builder`、`tests/ui`）→ 代码审计（无 `[MUST]`）→ 设计审查 → `ctest`（含新单测、DSL golden、O4 双跑）→ `CI/Quality/Portable` 全绿 → `DEPLOYED_OK`。源码仅 ASCII、LF、无 BOM；函数 ≤ 60 行；公开 API 英文 Doxygen 注释；禁止裸 new/delete、`std::filesystem`、mock 框架。
