# RHI 渲染硬件接口（crisp::rhi）架构规范

> 权威依据：`docs/ui/03-rewrite-proposal.md` §2.3（平台层例外条款）、`docs/ui/05-ui2-architecture.md` §4.2（`CtPaintBackend` 契约）/ §10（D1 记录式批、D2 脏区、D3 clip 记录期消解）、`docs/ui/06-ui3-architecture.md` §4.1（`CtPlatformWindow` 边界）、`AGENTS.md` 六项设计原则。
> 前置：UI1-UI6 + O4 全部 DEPLOYED_OK。
> 版本：**rev.2**（rev.1 经架构审查打回，18 项 [MUST] 全部修订；逐条修订见 §15）。

---

## 1. 范围与目标

### 1.1 目标与**可验证判据**

| # | 目标 | 判据（可测，写明边界） |
|---|------|------------------------|
| G1 | **几何级像素一致**：RHI 后端与 CPU 参考设备输出一致 | 对**仅含不透明实心填充**（`alpha == 255`）的控件树，参考设备与 GPU 后端**逐像素相同**。含文本 / `alpha < 255` / 抗锯齿的树**不在 G1 范围**（见 §1.3） |
| G2 | **设备抽象**：API 无关的 `CtRenderDevice` | NullDevice 覆盖全部翻译逻辑；D3D11 与 GL 共用同一份 `CtRhiPaintBackend` |
| G3 | **合批**：减少 draw call | `draws == 同管线连续段数`；**纯实心填充帧 `draws == 1`**（1000 矩形用例）；不承诺"任意帧 O(1)"（solid/glyph 交替最坏 = 段数） |
| G4 | **契约不变**：`CtPaintBackend` / `CtPainter` / 控件层零改动 | `src/ui/` 的 5 个虚方法签名不改；既有 `tests/ui` 用例（**133** 个 `TEST_CASE`，非平台层）零修改仍全绿 |
| G5 | **热路径零堆分配** | 一帧 N 条命令 → 顶点/上传路径 `malloc` 计数为 0（首次出现新字形除外，§7.3） |
| G6 | **失败可降级** | 设备创建失败返回 `CtRhiError`，应用可回退 PixelBuffer；**NullDevice 永远可用** |

### 1.2 非目标（Non-Goals）

| 能力 | 依据 |
|------|------|
| 3D 几何 / 场景图 / 相机 | GUI 框架；RHI 只服务 2D 记录命令 |
| 通用着色器编译器（glslang / DXC / SPIR-V 管线） | 只有 2 条绘制路径；用内置固定着色器（§9A） |
| 计算着色器 / 存储纹理 / 计算队列 | UI 绘制不需要；**特性枚举中也不出现 `kCompute`** |
| 多 GPU / 显式多队列 / 手动栅栏同步 | 单队列隐式同步足够 |
| 富文本排版（换行 / 双向 / 字形整形） | 沿用 UI2：单行文本 + 后端度量 |
| 跨线程绘制录制（Skia DDL 式） | 违背"线程规则显式"（§6） |
| **窗口系统**（创建 / 事件 / 生命周期） | 归 UI3 的 `CtPlatformWindow`。**但交换链归 RHI 平台设备后端**（rev.1 此处自相矛盾，C5） |

### 1.3 语义扩展（不在 G1 对比范围内）

| 扩展 | 说明 | 为何不在 G1 |
|------|------|------------|
| `alpha < 255` 的填充 | GPU 走预乘 + 混合；PixelBuffer **无混合**，直接覆盖并写 `a` | 两后端语义**本就不同**（UI2 §3.1 明确无 alpha 混合）。登记 RHI-D13 |
| 文本绘制 | PixelBuffer 的 `kDrawText` 是**每字符填满 `8×16` 实心色块**（`ct_paint_backend_pixel.cpp`），**不存在字形光栅器**；RHI 走 glyph atlas | 基线不同源（C3）。文本单独验收（§8） |
| 抗锯齿 / MSAA | 首版关闭 | 与逐像素对齐冲突 |

---

## 2. 经典案例对照（设计输入）

### 2.1 Qt QRhi

| QRhi 设计 | 本项目 | 理由 |
|-----------|--------|------|
| 资源 + 管线 + 命令缓冲三层抽象 | ✅ 采用 | 覆盖 D3D11/GL 的最小分层 |
| 工厂返回指针，调用方 `unique_ptr` 拥有 | ✅ 采用 | 对齐"所有权明确"（P5） |
| `QRhiResourceUpdateBatch`（每帧一次批量上传） | ✅ 采用 | 对齐 UI2 "一帧一 flush" |
| 明确"无源码/二进制兼容保证" | ⚠️ 部分 | 内部自用，但接口放独立头边界，允许演进 |
| 着色器统一编译为 SPIR-V + `.qsb` | ❌ 拒绝 | 需 Qt Shader Tools；改用内置固定着色器（§9A） |
| `QRhiRenderPassDescriptor` 兼容性校验 | ❌ 拒绝 | 首版只有一条绘制路径，兼容性是常量 |
| 特性标志运行期查询 | ✅ 采用（最小集） | 只需 `kTextureReadback` / `kMsaa` |

### 2.2 Skia

| Skia 设计 | 本项目 | 理由 |
|-----------|--------|------|
| `SkCanvas`（记录）→ `GrDirectContext` → `GrBackend*` | ✅ 同形状 | `CtPainter` → `CtRhiPaintBackend` → `CtRenderDevice` |
| 2D 批量合批、减少 state change | ✅ 核心 | G3 的来源 |
| Glyph atlas：字形光栅化一次进纹理 | ✅ 核心 | 文本从逐字 CPU 填充变成纹理采样 |
| 预乘 alpha 作为内部不变量 | ✅ 核心 | 否则边缘发黑；必须在顶点生成时预乘 |
| 延迟绘制 `GrDeferredDisplayList`（跨线程） | ❌ 拒绝 | 违背"线程规则显式"；UI 绘制固定 UI 线程 |
| `SkSurface` 统一离屏/窗口 | ✅ 采用 | `CtRenderTarget` 统一，便于逐像素对比 |

---

## 3. 分层架构

```mermaid
graph TD
    A["控件层<br/>CtWidgetBase / CtLabel / ..."] --> B["CtPainter<br/>记录式命令缓冲（不变）"]
    B --> C["CtPaintBackend 抽象（不变）"]
    C --> D["PixelBuffer 后端<br/>CPU 基线（无混合/无字形）"]
    C --> E["GDI 后端<br/>Win32 窗口"]
    C --> F["CtRhiPaintBackend<br/>命令 -> 顶点批 + atlas<br/>零平台 API"]
    F --> G["CtRenderDevice<br/>零 UI 类型"]
    F --> R["CtGlyphRasterizer<br/>纯接口"]
    R --> R1["GDI / FreeType 实现"]
    R --> R2["测试 stub"]
    G --> H["NullDevice<br/>捕获顶点快照"]
    G --> S["CtRenderDeviceRef<br/>CPU 参考光栅器"]
    G --> I["D3D11 设备"]
    G --> J["OpenGL 设备"]
```

### 3.1 层职责边界（强制，可审查）

| 层 | 职责 | 禁止（违反即审查打回） |
|----|------|------------------------|
| 控件层 | 决定画什么 | 不感知后端 |
| `CtPainter` | 状态机 + 记录 + 提交 | 不改（RHI 使其零改动） |
| `CtPaintBackend` 实现 | 消费 `CtPaintCmd` 批 | 除同层 CPU 后端外不得调平台 API |
| **`CtRhiPaintBackend`** | 命令 → 顶点/索引/draw cmd | **不得 include D3D/GL 头**；UI 语义只来自 `CtPaintCmd` |
| **`CtRenderDevice`** | 资源创建、帧提交、present | **不得 include 任何 `crisp::ui` 头**（§3.2） |
| 平台设备后端 | D3D11 / GL 具体调用 | 不含 UI 语义 |

### 3.2 类型隔离（修正 rev.1 的反向依赖 M1）

**`crisp::rhi` 不依赖 `crisp::ui` 的类型。** 几何在 RHI 侧自带值类型：

```cpp
namespace crisp::rhi {
/// RHI-local integer rect (device pixels). Deliberately NOT
/// crisp::ui::CtRect: the device layer must compile without any UI header
/// so it can be tested and substituted independently.
struct CtRhiRect { int x = 0, y = 0, width = 0, height = 0; };
struct CtRhiSize { int width = 0, height = 0; };
} // namespace crisp::rhi
```

唯一 ui→rhi 转换点：`CtRhiPaintBackend::flush()` 把 `CtRegion::bounds` 转成 `CtRhiRect`。

---

## 4. 完整接口（含 rev.1 缺失的声明）

### 4.1 基础类型与**统一失败通道**

```cpp
namespace crisp::rhi {

enum class CtRhiApi : std::uint8_t { kNull = 0, kRef, kD3D11, kOpenGL };

/// Capability bits. NOTE: no kCompute — compute is a non-goal (§1.2), and
/// rev.1's mention of it contradicted the enum (C6).
enum class CtRhiFeature : std::uint32_t {
    kNone            = 0,
    kTextureReadback = 1u << 0, ///< readRenderTarget() works
    kMsaa            = 1u << 1, ///< multisample targets (RHI5)
};

/// THE single failure channel (rev.1 mixed bool / nullptr / "CtResult-like",
/// and CtResult<T> is the thread-pool's variant<T, exception_ptr> — not
/// reusable here). Stable values so tests can assert WHY a path degraded.
enum class CtRhiError : std::uint8_t {
    kOk = 0,
    kDeviceCreationFailed,
    kUnsupportedFormat,
    kOutOfDeviceMemory,
    kSurfaceNotAttached,
    kSwapChainFailure,
    kTargetSizeInvalid,
    kReadbackUnsupported,
    kResourceLimit,
};
const char* toString(CtRhiError e) noexcept;

struct CtRhiSurfaceHandle { void* native = nullptr; }; ///< HWND / GL ctx

struct CtRhiDeviceDesc {
    CtRhiApi api = CtRhiApi::kNull;
    bool enableDebugLayer = false;
    int swapInterval = 1;
};

/// Factory: on failure returns nullptr and sets `err`. NO exception crosses
/// the RHI boundary (RHI-D9). Allocation failure is reported the same way
/// (rev.1 had noexcept + unique_ptr, which would terminate: M11).
std::unique_ptr<CtRenderDevice> createRenderDevice(
    const CtRhiDeviceDesc& desc, CtRhiError& err) noexcept;

} // namespace crisp::rhi
```

### 4.2 资源描述与管线

```cpp
enum class CtRhiPixelFormat : std::uint8_t {
    kRgba8Unorm = 0, ///< matches CtPixelFormat::kRgba8888
    kR8Unorm = 1,    ///< glyph atlas coverage
};

struct CtRhiTextureDesc {
    int width = 0, height = 0;
    CtRhiPixelFormat format = CtRhiPixelFormat::kRgba8Unorm;
    bool renderTarget = false;
};

struct CtRhiBufferDesc { std::size_t sizeBytes = 0; bool dynamic = false; };

/// Premultiplied alpha is the ONLY blend mode (RHI-D6).
enum class CtRhiBlend : std::uint8_t { kNone = 0, kPremultipliedAlpha = 1 };

/// Pipeline description (rev.1 referenced CtRhiPipelineDesc undefined: M4).
struct CtRhiPipelineDesc {
    CtRhiPixelFormat colorFormat = CtRhiPixelFormat::kRgba8Unorm;
    CtRhiBlend blend = CtRhiBlend::kPremultipliedAlpha;
    bool sampleTexture = false; ///< false = solid path, true = glyph path
    bool scissorEnabled = true;
};
```

### 4.3 顶点格式（修正 rev.1 的 `static_assert` 编译错误 C7）

```cpp
/// THE only vertex format. Colors are ALREADY premultiplied.
/// Layout: 4 floats (16B) + 1 packed RGBA word (4B) = 20 bytes, 4-byte
/// aligned -> sizeof is exactly 20. (rev.1 used 4 separate uint8 bytes and
/// asserted 24, which could never compile.)
struct CtRhiVertex {
    float x = 0, y = 0;     ///< device pixels
    float u = 0, v = 0;     ///< normalized UV (0 for the solid path)
    std::uint32_t rgba = 0; ///< packed R | G<<8 | B<<16 | A<<24, PREMULT.
};
static_assert(sizeof(CtRhiVertex) == 20, "vertex layout must stay packed");
static_assert(alignof(CtRhiVertex) == 4, "no hidden padding");
```

**容量按顶点数定容（修正 rev.1 的"C8 命令数 × 6"）**：

```cpp
/// Independent of kMaxPaintCmds: one drawText emits 6 vertices PER GLYPH,
/// so a command-based budget overflows immediately on a text frame.
/// 65536 verts * 20 B = 1.25 MB per backend.
inline constexpr std::uint32_t kMaxVertices = 65536;
inline constexpr std::size_t kMaxVertexBufferBytes =
    static_cast<std::size_t>(kMaxVertices) * sizeof(CtRhiVertex);
```

### 4.4 绘制命令与上传批

```cpp
struct CtRhiDrawCmd {
    CtRhiPipeline* pipeline = nullptr;
    const CtRhiBuffer* vertexBuffer = nullptr;
    std::uint32_t firstVertex = 0, vertexCount = 0;
    const CtRhiTexture* texture = nullptr; ///< nullptr = solid path
    CtRhiRect scissor;                     ///< = flush(damage), see §5.3
};

/// Per-frame upload batch (QRhi model), pre-allocated in the backend ctor;
/// add*() never allocates past its fixed capacity.
class CtRhiResourceUpdateBatch {
public:
    /// Upload into a dynamic buffer's SUB-RANGE (only the used vertex range
    /// is re-uploaded, not the whole capacity).
    void updateBuffer(CtRhiBuffer& buf, std::size_t offset, const void* data,
                      std::size_t bytes) noexcept;
    /// Upload a texture sub-rect => REQUIRED for incremental atlas patches
    /// (rev.1 lacked this: M5).
    void updateTexture(CtRhiTexture& tex, const CtRhiRect& region,
                       const void* pixels, std::size_t bytesPerRow) noexcept;
    bool overflowed() const noexcept;
};

struct CtRhiReadback {
    const std::uint8_t* pixels = nullptr; ///< owned by the device
    int width = 0, height = 0;
    CtRhiPixelFormat format = CtRhiPixelFormat::kRgba8Unorm;
};
```

### 4.5 glyph 光栅化：纯接口（修正 rev.1 的职责泄漏 C4 / M-C4）

```cpp
/// Font identity as a VIEW (no std::u16string): building a CtFont per
/// lookup would allocate on the hot path (M6).
struct CtFontKey {
    std::uint32_t pixelSize = 14;
    std::u16string_view family;
};

struct CtRhiTextMetrics { int width = 0; int height = 0; };

/// R8 coverage produced by a rasterizer.
struct CtGlyphBitmap {
    const std::uint8_t* coverage = nullptr; ///< rasterizer-owned
    int width = 0, height = 0;
    int bearingX = 0, bearingY = 0; ///< from the baseline origin
    int advance = 0;                ///< horizontal advance (px)
};

/// PURE INTERFACE: the atlas must NOT call a platform font API directly
/// (rev.1 claimed "core, zero platform headers" yet required one).
/// Platform impls (GDI / FreeType) live in the platform layer; tests inject
/// a deterministic stub (drives §8's atlas assertions).
class CtGlyphRasterizer {
public:
    virtual ~CtGlyphRasterizer() = default;
    /// Rasterize (font, codepoint) into R8 coverage; false = unsupported
    /// (the caller skips the glyph and counts it). NOT noexcept: a platform
    /// rasterizer may fail internally, and the atlas converts failure into
    /// a skip — no exception crosses the RHI boundary.
    virtual bool rasterize(const CtFontKey& font, char16_t codepoint,
                           CtGlyphBitmap& out) = 0;
    /// Real text metrics; also satisfies CtPaintBackend::fontMetrics.
    virtual bool metrics(const CtFontKey& font, std::u16string_view text,
                         CtRhiTextMetrics& out) = 0;
};
```

### 4.6 设备接口（完整）

```cpp
class CtRhiTexture {
public:
    virtual ~CtRhiTexture() = default;
    virtual const CtRhiTextureDesc& desc() const noexcept = 0;
};
class CtRhiBuffer {
public:
    virtual ~CtRhiBuffer() = default;
    virtual const CtRhiBufferDesc& desc() const noexcept = 0;
};
class CtRhiPipeline {
public:
    virtual ~CtRhiPipeline() = default;
};

class CtRenderDevice {
public:
    virtual ~CtRenderDevice() = default;

    virtual CtRhiApi api() const noexcept = 0;
    virtual bool supports(CtRhiFeature f) const noexcept = 0;

    /// Surface / off-screen target management. resizeTarget() recreates the
    /// swap chain (or the off-screen target) — rev.1 had no resize path
    /// (M7).
    virtual CtRhiError attachSurface(const CtRhiSurfaceHandle& h) noexcept = 0;
    virtual void detachSurface() noexcept = 0;
    virtual CtRhiError resizeTarget(int w, int h) noexcept = 0;

    /// Resource factories: CALLER owns the result; failure => nullptr + err.
    virtual std::unique_ptr<CtRhiTexture> createTexture(
        const CtRhiTextureDesc& d, CtRhiError& err) noexcept = 0;
    virtual std::unique_ptr<CtRhiBuffer> createBuffer(
        const CtRhiBufferDesc& d, CtRhiError& err) noexcept = 0;
    virtual std::unique_ptr<CtRhiPipeline> createPipeline(
        const CtRhiPipelineDesc& d, CtRhiError& err) noexcept = 0;

    /// Frame: uploads -> draws. Does NOT present (§5.1 frame contract).
    virtual CtRhiError beginFrame(CtRhiResourceUpdateBatch& uploads) noexcept = 0;
    virtual void draw(const CtRhiDrawCmd* cmds, std::size_t count) noexcept = 0;
    virtual CtRhiError endFrame() noexcept = 0;

    /// THE single present point (called from CtPaintBackend::present).
    virtual CtRhiError present() noexcept = 0;

    /// Off-screen backends: copy the color target.
    virtual bool readRenderTarget(CtRhiReadback& out) noexcept = 0;
};
```

### 4.7 `CtRhiPaintBackend`（rev.1 只引用未定义：M4）

```cpp
class CtRhiPaintBackend final : public crisp::ui::CtPaintBackend {
public:
    /// `device` / `rasterizer` are NOT owned (caller keeps them alive for
    /// this backend's whole lifetime — documented, P5).
    CtRhiPaintBackend(CtRenderDevice& device, CtGlyphRasterizer& rasterizer,
                      const CtRhiSize& surfaceSize);
    ~CtRhiPaintBackend() override;

    // --- CtPaintBackend: signatures unchanged (G4) ---
    crisp::ui::CtSize size() const noexcept override;
    void submitCommands(const crisp::ui::CtPaintCmd* cmds,
                        std::size_t count) noexcept override;
    void flush(const crisp::ui::CtRegion& damage) noexcept override;
    bool present(const crisp::ui::CtRect& rect) noexcept override;
    bool fontMetrics(const crisp::ui::CtFont& font,
                     const std::u16string_view& text,
                     crisp::ui::CtPaintMetrics& out) const noexcept override;

    // --- observability (§7A) ---
    struct Stats {
        std::uint64_t frameSeq = 0;
        std::uint32_t drawCalls = 0;
        std::uint32_t vertices = 0;
        std::uint32_t batches = 0;
        std::uint32_t atlasHits = 0;
        std::uint32_t atlasMisses = 0;
        std::uint32_t glyphsSkipped = 0;
        CtRhiError lastError = CtRhiError::kOk;
    };
    const Stats& stats() const noexcept;

private:
    void translateCommands(const crisp::ui::CtRegion& damage) noexcept;
    bool appendQuad(const CtRhiVertex quad[4]) noexcept;
    void flushBatch() noexcept;
    void startBatch(bool textured, const CtRhiRect& scissor) noexcept;

    CtRenderDevice& m_device;       ///< NOT owned
    CtGlyphRasterizer& m_rasterizer; ///< NOT owned
    CtGlyphAtlas m_atlas;            ///< value member
    const crisp::ui::CtPaintCmd* m_pendingCmds = nullptr;
    std::size_t m_pendingCount = 0;
    Stats m_stats;
};
```

---

## 5. 帧契约（修正 rev.1 的 present 矛盾 C1 / M-C1）

### 5.1 定案：`present()` 是唯一的 Present 点（RHI-D14）

既有调用顺序（由 `ct_backing_store.cpp` 固定，不可改）：

```
CtPainter::end()          -> backend->submitCommands(cmds, n)
                             backend->flush(damage)
CtBackingStore::flush()   -> backend->present(dirty)   // 依返回值写 kPainted
```

| 阶段 | RHI 动作 | present? |
|------|----------|----------|
| `submitCommands` | 只保存指针（契约允许指针在同步 flush 前有效） | — |
| `flush` | **翻译 → 组装 uploads → `beginFrame` → `draw` → `endFrame`** | **否** |
| `present(rect)` | 调设备 `present()`，`CtRhiError` → bool | **是（唯一一次）** |

**J2 契约因此成立**：`present()` 返回 false → `CtBackingStore` 不写 `kPainted`、不清 damage（UI2 §7.1 原语义）。`endFrame()` 只结束命令录制，**不**触碰交换链。

### 5.2 翻译时序（修正 rev.1 的上传时序颠倒 M5）

```
flush(damage):
  1. m_vertexCount = 0; batch 复位
  2. for cmd in pendingCmds:            // 单遍
       fillRect -> appendQuad(solid)     // 4 角，颜色预乘
       drawText -> 逐码点：
                     atlas.lookup()       // 命中 -> UV
                     未命中 -> rasterizer.rasterize() -> atlas.alloc()
                             -> 记录 "本帧 atlas patch 区域"
                     appendQuad(textured)
  3. uploads.updateBuffer(顶点缓冲, 0, scratch, usedBytes)   // 只传 used 段
     uploads.updateTexture(atlas, patchRect, coverage)        // 若有新字形
  4. device.beginFrame(uploads)         // 上传在此真正提交
  5. device.draw(batches, batchCount)
  6. device.endFrame()
```

**关键**：`beginFrame` 在**翻译完成之后**（rev.1 放在翻译前，本帧新字形永远进不了本帧上传）。

### 5.3 合批规则（修正 rev.1 的 scissor 误用 C2）

**事实**：UI2 的 clip/translate 在**记录期**已折算进 `CtPaintCmd` 坐标；`CtPaintCmd` **没有 clip 字段**（`ct_paint_cmd.h`）。因此：

| rev.1 的错误说法 | rev.2 定案 |
|---|---|
| "clip 作为 scissor 分组边界" | **scissor = `flush(damage)` 的单一矩形，整帧常量**（UI2 D2 单矩形脏区） |
| "scissor 交替 → draw 次数 = 段数" | 不适用（无 per-command scissor） |
| 切批键 = scissor | **切批键 = 管线状态（solid ↔ textured）** |

**合批不变量（RHI1a 测试断言）**：
1. 同管线连续段合成 **1 次** draw；
2. 顶点数 = 6 × quad 数（矩形 1 quad；字形 1 quad/码点）；
3. solid ↔ textured 交替处必须切批；
4. 顺序 = 记录顺序（不重排，UI 依赖 z 序）；
5. 顶点容量耗尽必须**中途切批**：不丢顶点、不分配。

### 5.4 坐标与像素对齐契约（rev.1 缺失 M-5.4）

| 项 | 定案 |
|----|------|
| 输入坐标 | `CtPaintCmd` 设备像素整数（UI2 D3 已折算 translate） |
| 顶点坐标 | `float(x)`、`float(y)`，**无半像素偏移**（quad 覆盖 `[x, x+w) × [y, y+h)`） |
| 纹理坐标 | `u = 0..1`，**NEAREST** 采样，`uv = (px + 0.5) / size` |
| Y 方向 | 统一 **Y 向下**（与 UI2 一致）；D3D11 视口直接匹配，OpenGL 在投影里翻转 |
| 视口 | `(0,0,surfaceW,surfaceH)`；scissor = damage rect |
| DPI | 首版 1:1；`resizeTarget` 由 owner 按 `surfaceSize()` 调用 |

---

## 6. 线程与所有权

| 规则 | 内容 |
|------|------|
| 设备归属 | 绑定创建线程；全方法 `assertSameThread`（复用 `CtThreadAffinity`），debug abort / release 返回 false + `CtRhiError` |
| 帧严格性 | `beginFrame` → `draw` → `endFrame` 成对不可重入；违反 = assert |
| 资源所有权 | 工厂返回 `unique_ptr`；设备**不**持有注册表；设备析构前调用方须释放资源 |
| 设备/光栅器所有权 | `CtRhiPaintBackend` **不拥有** device 与 rasterizer（构造引用 + 注释） |
| 窗口所有权 | 归 UI3 `CtPlatformWindow`；RHI 只持 `native` 副本；**交换链归 RHI 平台设备后端**（C5） |
| atlas 所有权 | `CtGlyphAtlas` 值成员归 `CtRhiPaintBackend` |
| 跨线程录制 | **明确不做**（无 DDL，RHI-D10） |

---

## 7. 零分配保证（修正容量与键类型）

### 7.1 分配点清单

| 路径 | 分配次数 | 手段 |
|------|----------|------|
| `fillRect` → 顶点 | 0 | 预分配 `m_vertexScratch`（`kMaxVertices`） |
| `drawText` → 顶点 | 0 | 同上；atlas 查找纯读 |
| atlas 键构造 | **0**（rev.1 会分配 M6） | **视图键** `CtFontKey{pixelSize, u16string_view family}`；仅在**首次插入**时拷贝到预分配槽位 |
| 命令 → 批 | 0 | 单遍，无中间容器 |
| 每帧上传 | 0 | `CtRhiResourceUpdateBatch` 定容 |
| **首次新字形** | 1 次光栅化 + 1 次小区域上传 | 非热路径（每 (font, cp) 一次），§7.3 |

### 7.2 容量（按顶点，不按命令）

```
kMaxVertices = 65536
20 B/vertex  ->  1.25 MB / backend
```

**为什么与 `kMaxPaintCmds` 无关**：一条 `drawText` 产生 `6 × 字符数` 顶点；按 `8192 × 6` 推算，一个文本帧立即溢出（rev.1 C8）。

**多窗口**：每窗口 × 每后端常驻 1.25 MB；32 位进程下 4 窗口 = 5 MB（可接受）；更紧时按 surface 分级（演进点）。

**超限**：顶点耗尽 → **中途 `flushBatch()` 续批**（零分配，代价是 draw 数上升），`stats().batches++`。

### 7.3 允许的分配（明确界定）

- atlas 首次插入字形（平台 rasterizer 内部可能临时分配）；
- atlas 页满时的**页扩容/重建**（§7.4）；
- 后端构造期一次性分配（顶点缓冲、atlas 纹理、上传批）。

以上**不在**逐帧热路径。

### 7.4 atlas 满的处理（修正 rev.1 不可实现的"回退 CPU" M3）

GPU 后端没有 CPU 表面，**无法"回退到 CPU 文本"**（rev.1 错误）。

| 优先级 | 策略 |
|--------|------|
| 1 | **第二页 atlas**（`kMaxAtlasPages = 2`），绘制时按页切批 |
| 2 | 两页都满 → **跳过该字形**：不绘制、`stats().glyphsSkipped++`、trace 记 `kAtlasFull` |
| 3 | 绝不为 atlas 满而丢帧或崩溃 |

---

## 7A. 可观测性（rev.1 完全缺失，违反 AGENTS.md 原则 2）

`CtRhiPaintBackend::Stats` 是一等公民，每帧更新，测试直接断言：

| 字段 | 语义 | 用例 |
|------|------|------|
| `frameSeq` | 递增帧号（从 1 开始） | 两次 flush → 1、2 |
| `drawCalls` / `batches` | 本帧 draw 与切批次数 | 1000 solid → `drawCalls == 1`；交替 → 段数 |
| `vertices` | 本帧顶点数 | 6 × quad |
| `atlasHits` / `atlasMisses` | 字形缓存统计 | 同一文本两次 → 第二次 hits 全增、misses 为 0 |
| `glyphsSkipped` | atlas 满跳过 | 注入小 atlas → 计数增加、无崩溃 |
| `lastError` | 本帧最后错误 | 注入 present 失败 → `kSwapChainFailure` |

**失败注入（G6 可测性，NullDevice 提供）**：

```cpp
void failNextBeginFrame() noexcept;
void failNextPresent() noexcept;
void failNextCreateTexture() noexcept;
```

使 J2（present 失败不写 kPainted）、降级、错误传播都能在 `rhi_tests` 覆盖，**不依赖真窗口**（补 RHI3 验收缺口）。

---

## 8. 测试计划

| 层 | 测试 | 判据 |
|----|------|------|
| **Null（几何级）** | 顶点黄金断言 | 单矩形 → 4 顶点恰为 `(x,y) (x+w,y) (x+w,y+h) (x,y+h)`；颜色 `== premultiply(color)`；UV 全 0 |
| **Null（几何级）** | 顶点流快照/CRC | 整帧顶点流与黄金值逐字节一致（rev.1 只断言计数，漏数值错误 M2） |
| **Null** | 合批 | 1000 同管线矩形 → `drawCalls == 1`、`vertices == 6000` |
| **Null** | 切批 | solid/textured 交替 N 段 → `drawCalls == N`、顺序不变 |
| **Null** | 容量中途切批 | 强制小容量 → 无丢顶点、`batches` 增加、分配 0 |
| **Null** | 零分配 | 一帧 N 命令 → `g_allocCount == 0`（复用 `tests/ui/alloc_tracking.h`） |
| **Null** | 线程/帧契约 | 异线程 beginFrame → 降级；重入 → assert |
| **Null** | **失败注入** | `failNextPresent` → `present()` false、`lastError == kSwapChainFailure`、J2 成立 |
| **atlas（stub）** | 缓存 | 同一字形两次 → 第二次 `rasterize` 调用 0 次 |
| **atlas（stub）** | 页满 | 小容量 → 第 3 页字形 `glyphsSkipped++`，无崩溃 |
| **atlas** | 预乘/采样 | stub 覆盖率 0..255 → 顶点色 `textColor × coverage` 预乘；混合 `ONE / ONE_MINUS_SRC_ALPHA` |
| **Ref 设备** | 参考光栅 | 顶点流软件光栅化 → 与 PixelBuffer 对**实心矩形**树逐像素一致 |
| **D3D11 离屏** | 像素一致 | 仅不透明实心填充的控件树 → 与 Ref 逐像素相同（RHI2） |
| **D3D11 窗口** | 冒烟 + resize | present 成功；`resizeTarget` 后重绘正确 |
| **OpenGL 离屏** | 像素一致 | 同 D3D11（RHI4） |
| **CI 无 GPU** | SKIP | 见 §8.1 |

### 8.1 无 GPU 环境的 SKIP 机制（rev.1 只有文字 M10）

```cmake
option(CRISP_GPU_TESTS "Register the D3D11/GL test targets" ON)
```

- `CRISP_GPU_TESTS=OFF` → **不注册** `rhi_d3d11_tests` / `rhi_gl_tests`（CI 默认不存在，不可能红）；
- 注册时测试入口探测设备：失败打印 `SKIP: <reason>` 并 `return 77`；
- ctest：`set_tests_properties(... SKIP_RETURN_CODE 77)` → 显示 Skipped 而非 Failed；
- `rhi_tests`（Null + atlas + Ref）**永远注册**（无 GPU 依赖）。

---

## 9. 模块结构与构建

```
src/rhi/
├── ct_rhi_types.h                  值类型 + CtRhiError（零 ui/平台依赖）
├── ct_render_device.h              纯接口（零 ui 头，§3.2）
├── ct_glyph_rasterizer.h           纯接口（CtFontKey/CtGlyphBitmap）
├── ct_glyph_atlas.h/.cpp           图集（仅依赖 rasterizer 接口）
├── ct_rhi_paint_backend.h/.cpp     CtPaintBackend 实现（唯一 ui→rhi 转换点）
├── ct_render_device_ref.h/.cpp     CPU 参考设备（软件光栅，中间检查点）
├── null/ct_render_device_null.h/.cpp
├── d3d11/ct_render_device_d3d11.h/.cpp   (if(WIN32))
└── gl/ct_render_device_gl.h/.cpp         (if(WIN32) or Qt6_FOUND)
```

```cmake
add_library(crisp_rhi STATIC
    ct_glyph_atlas.cpp
    ct_rhi_paint_backend.cpp
    ct_render_device_ref.cpp
    null/ct_render_device_null.cpp)
target_link_libraries(crisp_rhi PUBLIC crisp::ui)
target_compile_definitions(crisp_rhi PRIVATE CRISP_RHI_NO_PLATFORM)

if(WIN32)
    target_sources(crisp_rhi PRIVATE d3d11/ct_render_device_d3d11.cpp)
    target_link_libraries(crisp_rhi PRIVATE d3d11 dxgi)
endif()
```

**依赖纪律（可机械检查）**：`ct_rhi_types.h` / `ct_render_device.h` / `ct_glyph_rasterizer.h` 中**不得出现** `crisp::ui::`、`<d3d11.h>`、`<windows.h>`、`<GL/*>`。审查时 grep 即可验证。

### 9A. 着色器与 GL 函数表策略（rev.1 缺失 M13）

| 项 | 定案 |
|----|------|
| 着色器数量 | **2 个**：`solid`（顶点色直出）、`glyph`（采样 R8 atlas × 顶点色） |
| 形式 | GL：内嵌 GLSL 源；D3D11：首版运行期 `D3DCompile` 编译一次（不提交二进制 blob），失败 → `kDeviceCreationFailed` |
| GL 函数表 | **自研最小 loader**（约 25 个入口），**不引入 GLEW/glad**（零第三方依赖）；启动期逐个校验非空 |
| 混合方程 | `src = ONE`, `dst = ONE_MINUS_SRC_ALPHA`（预乘）；采样 `NEAREST` |
| atlas padding | 每 cell 四周 **1 px padding**（防边界污染；NEAREST 下也保留，便于将来切 LINEAR） |

---

## 10. 决策日志（RHI-D1–Dn）

| 编号 | 裁决 | 结论 | 依据 |
|------|------|------|------|
| RHI-D1 | 第三方 RHI | **否**，自研 | 零框架依赖 |
| RHI-D2 | 着色器策略 | **内置固定着色器**（2 个），不引入 glslang/DXC | 只有 2 条绘制路径 |
| RHI-D3 | 首版后端 | **Null + Ref + D3D11**，OpenGL 次之 | D3D11 覆盖目标平台 |
| RHI-D4 | 合批粒度 | **切批键 = 管线状态**；scissor = 整帧 damage 常量 | `CtPaintCmd` 无 clip 字段（C2） |
| RHI-D5 | 文本路径 | **glyph atlas quad**；页满 → 跳过 + 计数（**不回退 CPU**） | GPU 无 CPU 表面（C-Fix） |
| RHI-D6 | alpha 模型 | **预乘 alpha 不变量**，`ONE/ONE_MINUS_SRC_ALPHA` | 否则边缘发黑 |
| RHI-D7 | 顶点容量 | **按顶点 `kMaxVertices=65536`**（1.25 MB），超限中途切批 | 文本 6 顶点/字形（C8） |
| RHI-D8 | 资源所有权 | 工厂返回 `unique_ptr`，设备无注册表 | QRhi + P5 |
| RHI-D9 | 错误模型 | **`CtRhiError` + 返回值**，异常不跨边界；不复用 `CtResult<T>` | 与事件/线程一致 |
| RHI-D10 | 跨线程录制 | **不做**（无 DDL） | 线程规则显式 |
| RHI-D11 | 与 `CtPaintBackend` 关系 | **新增实现**，5 个虚方法签名零改动 | G4 |
| RHI-D12 | sRGB | 首版 `kRgba8Unorm`（无 sRGB 转换） | 逐像素对齐 |
| RHI-D13 | `alpha < 255` | **RHI 语义扩展**，不参与 G1 | PixelBuffer 无混合（C9） |
| RHI-D14 | present 归属 | **`present()` 唯一 Present 点**；`endFrame` 不碰交换链 | J2 依赖返回值（C1） |
| RHI-D15 | 上传时序 | **翻译 → uploads → beginFrame → draw → endFrame** | 新字形须当帧生效 |
| RHI-D16 | 交换链归属 | **RHI 平台设备后端**，`resizeTarget` 重建 | 修正非目标表述（C5） |
| RHI-D17 | 光栅化职责 | **`CtGlyphRasterizer` 纯接口**，平台实现 | atlas 核心层零平台依赖（C4） |

---

## 11. 里程碑与验收

| 里程碑 | 内容 | 验收（每步自证） |
|--------|------|------------------|
| **RHI0** | 本方案 + 架构审查 | `READY_FOR_CODING` |
| **RHI1a** | `ct_rhi_types.h` + `CtRenderDevice` 接口 + **NullDevice（顶点快照）** + **Ref 设备** + `CtRhiPaintBackend` 的**实心路径** | 几何级断言：顶点坐标/预乘色/UV；1000 矩形 1 draw；切批；容量中途切批；零分配；失败注入；Ref vs PixelBuffer 实心树逐像素一致 |
| **RHI1b** | `CtGlyphRasterizer` 接口 + stub + `CtGlyphAtlas`（两页）+ 文本批 | atlas 缓存/页满/预乘采样；文本批 UV 落在 cell 内；`glyphsSkipped` 可观测 |
| **RHI2** | D3D11 设备（离屏 → 读回） | `rhi_pixel_compare`：D3D11 vs Ref 逐像素一致（仅不透明实心） |
| **RHI3** | D3D11 窗口 present + `resizeTarget` | 真实窗口冒烟；present 失败 → J2（逻辑已由 Null 注入用例覆盖） |
| **RHI4** | OpenGL 设备 | 同 RHI2（跨后端一致） |
| RHI5（可选） | MSAA / D3D12 / Vulkan | — |

**RHI1 拆 1a/1b**（rev.1 单里程碑过大，且 1b 依赖当时未定义的 rasterizer 接口）。

每步流程：编码 → 审计子agent → 修复 → 审查子agent → 修复 → 测试部署 → `DEPLOYED_OK`。

---

## 12. 风险与缓解

| 风险 | 影响 | 缓解 |
|------|------|------|
| 逐像素一致难达成 | RHI2/RHI4 卡住 | 只对比**不透明实心矩形**；整数坐标、NEAREST、无 MSAA；Ref 设备把问题前移到 RHI1a |
| 文本基线不同源 | G1 无法覆盖文本 | **显式剔除**文本；atlas 独立验收（stub 确定性输出） |
| MinGW 8.1 下 D3D11 | 编译/链接失败 | COM 自研 RAII 包装；`__uuidof` 在 MinGW 需 `-fms-extensions`——**RHI2 第一步先写 20 行 spike 验证**，失败则用显式 `IID_*` GUID 常量 |
| GL loader 自研有遗漏 | 运行期空指针 | 只取 25 个入口，启动期逐个校验并 trace |
| 顶点缓冲 1.25 MB × 窗口数 | 32 位内存 | 登记上限（4 窗口 = 5 MB）；演进按 surface 分级 |
| 32 位地址空间 | atlas + 多窗口 | atlas 两页 512²×2 = 512 KB；总预算 < 8 MB |
| 无 GPU CI | 测试红 | `CRISP_GPU_TESTS=OFF` 不注册 + 77 skip（§8.1） |

---

## 13. 开放问题（Open Questions）

| # | 问题 | 倾向方案 | 裁决点 |
|---|------|----------|--------|
| 1 | atlas R8 的采样过滤 | 首版 **NEAREST** + 1px padding；LINEAR 留 RHI5 | RHI1b 编码前 |
| 2 | atlas 页数 | `kMaxAtlasPages = 2`（512² × 2） | RHI1b |
| 3 | `fontMetrics` 实现来源 | **`CtGlyphRasterizer::metrics`**（真实度量） | RHI1b |
| 4 | MSAA | 首版**否** | RHI5 |
| 5 | D3D11 立即 vs 延迟上下文 | **立即上下文** | RHI2 |
| 6 | `CtBackingStore` 与 RHI 边界 | 前者不感知 RHI；RHI 自持 present | ✅ 定案（RHI-D14） |
| 7 | 多窗口顶点缓冲共享 | 首版每后端独立 | RHI5 若内存紧张再议 |

---

## 14. 后续

- 通过审查 → RHI1a 编码。
- 落地后 `docs/status.md` 增列"渲染（RHI）"行，并把 ui 用例数从 121 更新为实际值（当前 **133**，见 §15 C10）。

---

## 15. 修订记录（rev.1 → rev.2）

| # | rev.1 缺陷 | rev.2 修订 | 位置 |
|---|-----------|-----------|------|
| C1 | present 归属两说并存，破坏 J2 | **RHI-D14**：`present()` 唯一 Present 点 | §5.1 |
| C2 | clip→scissor 分组不可实现（无 clip 字段） | scissor = 整帧 damage；切批键 = 管线 | §5.3 |
| C3 | "复用 PixelBuffer 字形逻辑"不成立（只画 8×16 实心块） | 文本移出 G1；atlas 独立验收 | §1.3, §8 |
| C4 | atlas 声明零平台依赖却需平台字体 API | `CtGlyphRasterizer` 纯接口 | §4.5, RHI-D17 |
| C5 | 非目标"不做交换链" vs RHI3 必须建交换链 | 交换链归 RHI 平台后端 | §1.2, RHI-D16 |
| C6 | 特性提 `kCompute` 但枚举无此项 | 枚举只留 `kTextureReadback`/`kMsaa` | §4.1 |
| C7 | `static_assert(sizeof==24)` 与实际 20 不符 | 打包 `uint32_t rgba`，断言 20 | §4.3 |
| C8 | 顶点容量按命令数×6（文本溢出） | 按顶点 `kMaxVertices`，超限切批 | §4.3, §7.2 |
| C9 | `alpha<255` 走混合 → G1 不成立 | 语义扩展，移出 G1 | §1.3, RHI-D13 |
| C10 | ui 用例 121 vs 实际 133 | 补来源说明并同步 status.md | §14 |
| M1 | 设备层用 `crisp::ui::CtRect`（反向依赖） | 自带 `CtRhiRect` | §3.2 |
| M2 | Null 只断言计数，数值错误漏到 RHI2 | 顶点快照 + 几何级黄金断言 | §8 |
| M3 | atlas 满"回退 CPU"不可实现 | 两页 → 跳过 + 计数 | §7.4, RHI-D5 |
| M4 | `CtRhiPaintBackend`/Null/工厂/资源类未定义 | §4.5–4.7 补完整声明 | §4 |
| M5 | 上传时序颠倒 | 翻译 → uploads → beginFrame | §5.2, RHI-D15 |
| M6 | `ensureGlyph(CtFont)` 热路径分配 | 视图键 `CtFontKey` | §7.1 |
| M7 | 无 resize/DPI 契约 | `resizeTarget` + §5.4 | §4.6, §5.4 |
| M8 | 缺可观测性 | §7A `Stats` + 失败注入 | §7A |
| M9 | RHI1 无可像素验证的中间产物 | 新增 **Ref 设备** + 1a/1b 拆分 | §11 |
| M10 | CI 无 GPU skip 只有文字 | `CRISP_GPU_TESTS` + 77 | §8.1 |
| M11 | `noexcept` 返回 `unique_ptr`（terminate） | nullptr + `CtRhiError&` | §4.1 |
| M12 | 无统一失败通道 | 统一 `CtRhiError` | §4.1, RHI-D9 |
| M13 | 缺着色器来源与 GL 函数表策略 | §9A | §9A |
| M14 | G3 "O(1) draw" 过强 | 改为"同管线段数"，纯实心帧 1 | §1.1 |

---

READY_FOR_REVIEW
