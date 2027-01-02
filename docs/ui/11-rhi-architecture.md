# RHI 渲染硬件接口（crisp::rhi）架构规范

> 权威依据：`docs/ui/03-rewrite-proposal.md` §2.3（平台层例外条款）、`docs/ui/05-ui2-architecture.md` §4.2（`CtPaintBackend` 契约）/ §10（D1 记录式批、D2 脏区、D3 clip 记录期消解）、`docs/ui/06-ui3-architecture.md` §4.1（`CtPlatformWindow` 边界）、`AGENTS.md` 六项设计原则。
> 前置：UI1-UI6 + O4 全部 DEPLOYED_OK。
> 版本：**rev.9**（rev.1-5 经架构审查打回；rev.7 为 RHI1a 实现回写，rev.8 为 RHI2/RHI3 实现回写，rev.9 为 RHI7 sRGB 实现回写。修订见 §15-§21）。

---

## 1. 范围与目标

### 1.1 目标与**可验证判据**

| # | 目标 | 判据（可测，写明边界） |
|---|------|------------------------|
| G1 | **几何级像素一致**：RHI 后端与 CPU 参考设备输出一致 | 对**仅含不透明实心填充**（`alpha == 255`）的控件树，参考设备与 GPU 后端**逐像素相同**。含文本 / `alpha < 255` / 抗锯齿的树**不在 G1 范围**（见 §1.3） |
| G2 | **设备抽象**：API 无关的 `CtRenderDevice` | NullDevice 覆盖全部翻译逻辑；D3D11 与 GL 共用同一份 `CtRhiPaintBackend` |
| G3 | **合批**：减少 draw call | `draws == 同 (管线, 纹理) 连续段数`；**纯实心填充帧 `draws == 1`**（1000 矩形用例）；不承诺"任意帧 O(1)"（solid/glyph 交替最坏 = 段数） |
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
| sRGB framebuffer（RHI7） | `kRgba8UnormSrgb = 2`，确定性 CPU 编码 + UNORM 存储；G1-sRGB 只比较编码字节 | 与硬件 sRGB attachment 的驱动差异隔离；旧 G1 仍只约束 `kRgba8Unorm`（docs/ui/15 `DEPLOYED_OK`） |

---

## 2. 经典案例对照（设计输入）

### 2.1 Qt QRhi

| QRhi 设计 | 本项目 | 理由 |
|-----------|--------|------|
| 资源 + 管线 + 命令缓冲三层抽象 | ✅ 采用 | 覆盖 D3D11/GL 的最小分层 |
| 工厂返回指针，调用方 `unique_ptr` 拥有 | ✅ 采用 | 对齐"所有权明确"（P5） |
| 每帧批量上传的**语义**（一次提交、批量生效） | ⚠️ **部分采用**：只取语义；不建 batch 对象（§4.4），上传走 `device.uploadVertices/uploadTexture` | rev.3-5 曾引入 batch 对象，与零分配 ctor 及设备直传双通道冲突，已删除 |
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
/// One draw call. There is NO vertexBuffer field (rev.6): the device owns a
/// single internal STREAMING vertex buffer, uploadVertices() writes into it,
/// and draw() reads from it. Leaving a "vertex buffer" pointer here would
/// give the same object two identities (a pointer the device ignores vs. the
/// one it actually reads).
struct CtRhiDrawCmd {
    CtRhiPipeline* pipeline = nullptr;
    std::uint32_t firstVertex = 0, vertexCount = 0;
    const CtRhiTexture* texture = nullptr; ///< nullptr = solid path
    CtRhiRect scissor;                     ///< = flush(damage), see §5.3
};

// NOTE (rev.5): there is NO CtRhiResourceUpdateBatch type. An earlier
// revision carried one "per-frame batch" object while the device also
// exposed uploadVertices()/uploadTexture() directly - two competing upload
// channels, with the batch one contradicting the zero-allocation ctor.
// The device methods below are the SINGLE channel: the backend translates
// and uploads segment by segment (section 5.2).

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
    /// (the caller skips the glyph and counts it).
    virtual bool rasterize(const CtFontKey& font, char16_t codepoint,
                           CtGlyphBitmap& out) = 0;
    /// Real text metrics; also satisfies CtPaintBackend::fontMetrics.
    virtual bool metrics(const CtFontKey& font, std::u16string_view text,
                         CtRhiTextMetrics& out) = 0;
};
```

**异常边界（rev.2 自查补充）**：`rasterize()` / `metrics()` **不声明 `noexcept`**（平台实现可能内部失败），但它们的调用点全部位于 `noexcept` 函数内（`flush` 是基类 `noexcept`，`fontMetrics` 也是）。因此：

> `CtRhiPaintBackend` 必须在这两个调用点各自 `try { ... } catch (...) { ... }`，把异常转成"跳过该字形 + `stats().glyphsSkipped++` + trace"或"返回 false"。**异常绝不允许逃出 `flush` / `fontMetrics`**（否则 `noexcept` 直接 `std::terminate`）。

这一条是 §10 RHI-D9（异常不跨边界）在**调用点**的落地方式，编码时必须在 RHI1b 的首个提交中体现，并有对应测试（注入一个会抛的 stub rasterizer → 进程不终止 + 计数增加）。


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

    // --- frame (section 5) ---
    //
    // Frame model (rev.4): flush() renders into the PERSISTENT color target,
    // present() copies the WHOLE target to the backbuffer and presents.
    //
    // Why the copy is FULL, not damage-only (rev.3 got this wrong): a flip
    // model swap chain does NOT preserve backbuffer contents, so after
    // Present() every backbuffer pixel is undefined. Copying only the damage
    // rect would leave the rest of the displayed frame garbage. The damage
    // optimization pays off by reducing RASTERIZATION (draw calls), not by
    // shipping fewer pixels. `dirtyHint` is only a hint to the desktop
    // compositor (D3D11 Present1); it never limits the copy.
    virtual CtRhiError beginFrame(CtRhiTexture* colorTarget) noexcept = 0;

    /// Upload the vertices of ONE segment into the device's internal
    /// STREAMING vertex buffer with DISCARD semantics (the driver may rename
    /// the buffer). Safe to call many times per frame: the backend uploads
    /// the next segment only after the previous draw was recorded, so there
    /// is no GPU hazard.
    ///
    /// OWNERSHIP (rev.6, resolves the two-identities defect): the buffer is
    /// created BY THE DEVICE ONCE during init() (beginFrame never recreates it) with
    /// `{ sizeBytes = kMaxVertexBufferBytes, dynamic = true }`; it is never
    /// exposed to the caller and never appears in a draw command.
    virtual CtRhiError uploadVertices(const CtRhiVertex* verts,
                                      std::uint32_t count) noexcept = 0;
    /// Upload a texture sub-rect (atlas patches).
    virtual CtRhiError uploadTexture(CtRhiTexture& tex, const CtRhiRect& region,
                                     const void* pixels,
                                     std::size_t bytesPerRow) noexcept = 0;

    virtual void draw(const CtRhiDrawCmd* cmds, std::size_t count) noexcept = 0;
    virtual CtRhiError endFrame() noexcept = 0;

    /// Copy the WHOLE persistent color target to the swap chain backbuffer.
    virtual CtRhiError blitColorTargetToBackbuffer(
        const CtRhiRect& dirtyHint) noexcept = 0;

    /// THE single present point (called from CtPaintBackend::present).
    virtual CtRhiError present() noexcept = 0;

    /// Off-screen backends: copy the color target. Returns CtRhiError so
    /// kReadbackUnsupported is a REACHABLE value (rev.2 复审 WARN: a bool
    /// return made that enum a dead branch).
    virtual CtRhiError readRenderTarget(CtRhiReadback& out) noexcept = 0;
};
```

### 4.7 `CtRhiPaintBackend`（rev.1 只引用未定义：M4）

```cpp
class CtRhiPaintBackend final : public crisp::ui::CtPaintBackend {
public:
    /// TWO-PHASE construction. NEITHER phase may throw: the ctor only stores
    /// references and sizes (ZERO allocation, so an OOM cannot terminate -
    /// rev.3 allocated the 1.25 MB scratch here, which contradicted G6), and
    /// every allocation and every failable resource creation happens inside
    /// init(), which reports CtRhiError.
    /// A backend whose init() failed is INERT: size() == {0,0} (the painter
    /// refuses the session) and flush/present return false.
    /// `device` / `rasterizer` are NOT owned (caller keeps them alive for
    /// this backend's whole lifetime - documented, P5).
    CtRhiPaintBackend(CtRenderDevice& device, CtGlyphRasterizer& rasterizer,
                      const CtRhiSize& surfaceSize) noexcept;
    ~CtRhiPaintBackend() override;

    /// Allocate the CPU scratch (1.25 MB), create m_colorTarget and both
    /// pipelines, and init the atlas pages. Call once, on the device's
    /// thread. (The STREAMING VERTEX BUFFER is the DEVICE's, not the
    /// backend's - see uploadVertices().) On failure the backend stays inert (G6).
    ///
    /// ALLOCATION FAILURE IS MAPPED, NOT FATAL: the body wraps every
    /// allocation in `new (std::nothrow)` (or try/catch around
    /// std::bad_alloc) and returns kOutOfDeviceMemory. `noexcept` here means
    /// "never propagates", NOT "may terminate on OOM" (rev.4 moved the
    /// allocation into init() but still let bad_alloc escape).
    CtRhiError init() noexcept;
    bool isReady() const noexcept { return m_ready; }

    /// OWNER-driven surface resize (section 5.5): recreates m_colorTarget and
    /// the device target. On failure the backend becomes inert.
    CtRhiError resizeSurface(int width, int height) noexcept;

    /// The persistent authoritative image (section 5.0). Exposed so tests and
    /// the GPU pixel-comparison read back the FULL frame instead of the
    /// backbuffer.
    CtRhiTexture* colorTarget() noexcept { return m_colorTarget.get(); }

    /// Cross-frame diagnostics (section 7B).
    const CtRhiTrace& trace() const noexcept { return m_trace; }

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
    /// Batch key = (pipeline, texture) pair (RHI-D19). `pageTexture` is
    /// null for the solid path; the atlas page is implied by the texture
    /// (a page index would be redundant - rev.4 carried both).
    void startBatch(CtRhiPipeline& pipeline, CtRhiTexture* pageTexture,
                    const CtRhiRect& scissor) noexcept;

    CtRenderDevice& m_device;        ///< NOT owned
    CtGlyphRasterizer& m_rasterizer; ///< NOT owned
    CtGlyphAtlas m_atlas;            ///< value member
    /// The AUTHORITATIVE image (section 5.0): persists across frames, so a
    /// damage-only repaint keeps the untouched pixels.
    std::unique_ptr<CtRhiTexture> m_colorTarget;
    std::unique_ptr<CtRhiPipeline> m_solidPipeline;
    std::unique_ptr<CtRhiPipeline> m_glyphPipeline;
    /// Pre-allocated CPU scratch (kMaxVertices) - the zero-alloc path.
    std::unique_ptr<CtRhiVertex[]> m_vertexScratch;
    std::uint32_t m_vertexCount = 0;
    /// THE single in-flight batch. flushBatch() submits it immediately, so
    /// there is never more than one outstanding batch - an array plus a
    /// count would contradict the "flush on every key change" model
    /// (rev.4 carried both).
    CtRhiDrawCmd m_batch{};
    bool m_ready = false;
    /// The size passed to the constructor (used by init() unless a
    /// resizeSurface() arrived first).
    CtRhiSize m_surfaceSize{};
    /// The size to use at init(): set by a resizeSurface() that arrives
    /// BEFORE init() (section 5.5). Zero means "use m_surfaceSize".
    CtRhiSize m_pendingSize{};
    /// Cross-frame phase ring (section 7B): 256 records, no per-record
    /// allocation.
    CtRhiTrace m_trace;
    const crisp::ui::CtPaintCmd* m_pendingCmds = nullptr;
    std::size_t m_pendingCount = 0;
    Stats m_stats;
};
```

---

## 4A. atlas / NullDevice / Ref 设备的完整声明（rev.2 复审 M4 闭合）

### 4A.1 `CtGlyphAtlas`

```cpp
/// Multi-page glyph cache. Pages are R8 textures of kAtlasPageSize^2 with a
/// 1 px gutter around every cell (section 9A). NOT thread-safe; owned by
/// CtRhiPaintBackend and used only on the UI thread.
class CtGlyphAtlas {
public:
    static constexpr int kAtlasPageSize = 512;
    static constexpr int kMaxPages = 2;
    static constexpr int kCellGutterPx = 1;

    /// One cached glyph: its page, texture coords, size and bearing.
    struct Cell {
        std::uint8_t page = 0;
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
        int width = 0, height = 0;
        int bearingX = 0, bearingY = 0;
        int advance = 0;
    };

    /// Look up only (pure read, zero allocation).
    bool lookup(const CtFontKey& font, char16_t cp, Cell& out) const noexcept;

    /// Insert: rasterize through the injected rasterizer and allocate a
    /// cell. Returns false when the glyph is unsupported or all pages are
    /// full (the caller skips the glyph and counts it).
    /// NOT on the per-frame hot path: one call per new (font, cp).
    /// Any exception from the rasterizer is caught HERE and reported as
    /// false (section 4.5 exception boundary).
    bool ensure(const CtFontKey& font, char16_t cp, Cell& out) noexcept;

    /// The pages touched (allocated) since the last clearPatches() call -
    /// drives the per-frame texture uploads.
    /// One pending upload: WHERE plus the staged COVERAGE PIXELS. The
    /// atlas keeps a staging copy because uploadPatches() runs in the
    /// NEXT frame (section 5.2 deferral), so the source must outlive the
    /// insertion call.
    struct Patch {
        std::uint8_t page = 0;
        int x = 0, y = 0, width = 0, height = 0;
        const std::uint8_t* pixels = nullptr; ///< staged R8 coverage
        std::size_t bytesPerRow = 0;
    };
    static constexpr int kMaxPatchesPerFrame = 8;
    const Patch* patches() const noexcept;
    int patchCount() const noexcept;
    void clearPatches() noexcept;

    /// Page textures for the pipeline bindings (nullptr until allocated).
    CtRhiTexture* pageTexture(std::uint8_t page) const noexcept;

    /// Allocate the page textures through the device (init() phase).
    CtRhiError initPages(CtRenderDevice& device,
                         CtGlyphRasterizer& rasterizer) noexcept;
    /// Upload the pending patches (called from the frame's upload batch).
    /// Upload the pending patches through the device (the SINGLE upload
    /// channel - there is no batch object, section 4.4). Returns kOk when
    /// there was nothing to upload.
    /// Upload the pending patches through the device (the SINGLE upload
    /// channel - no batch object, section 4.4).
    ///
    /// POST-CONDITION: on success the patch list is CLEARED (clearPatches()
    /// runs inside); on failure the list is KEPT so the next frame retries.
    /// Returns kOk when there was nothing to upload.
    ///
    /// STAGING (W3): the coverage pixels are copied into a PRE-ALLOCATED
    /// staging block owned by the atlas - sized
    /// `kMaxPatchesPerFrame * kMaxGlyphPixels` bytes (worst case), allocated
    /// in initPages(). No per-glyph allocation on the frame path (G5).

private:
    struct Slot; ///< implementation detail (hash -> cell, page allocator)
};
```

**跨页 patch**：`Patch` 是**多矩形列表**（`kMaxPatchesPerFrame`），不是单矩形 —— 一帧内新字形可能落在不同页（rev.2 复审 SUGGEST）。

### 4A.2 `CtRenderDeviceNull`

```cpp
/// Headless device: records the submitted vertex stream and draw commands so
/// geometry can be asserted WITHOUT a GPU (rev.2 复审 M2: counting alone
/// would let coordinate/colour bugs slip to RHI2).
class CtRenderDeviceNull final : public CtRenderDevice {
public:
    explicit CtRenderDeviceNull(const CtRhiSize& surfaceSize) noexcept;

    // --- CtRenderDevice ---
    CtRhiApi api() const noexcept override { return CtRhiApi::kNull; }
    bool supports(CtRhiFeature f) const noexcept override;
    CtRhiError attachSurface(const CtRhiSurfaceHandle& h) noexcept override;
    void detachSurface() noexcept override;
    CtRhiError resizeTarget(int w, int h) noexcept override;
    std::unique_ptr<CtRhiTexture> createTexture(
        const CtRhiTextureDesc& d, CtRhiError& err) noexcept override;
    std::unique_ptr<CtRhiBuffer> createBuffer(
        const CtRhiBufferDesc& d, CtRhiError& err) noexcept override;
    std::unique_ptr<CtRhiPipeline> createPipeline(
        const CtRhiPipelineDesc& d, CtRhiError& err) noexcept override;
    CtRhiError beginFrame(CtRhiTexture* colorTarget) noexcept override;
    CtRhiError uploadVertices(const CtRhiVertex* verts,
                              std::uint32_t count) noexcept override;
    CtRhiError uploadTexture(CtRhiTexture& tex, const CtRhiRect& region,
                             const void* pixels,
                             std::size_t bytesPerRow) noexcept override;
    void draw(const CtRhiDrawCmd* cmds, std::size_t count) noexcept override;
    CtRhiError endFrame() noexcept override;
    CtRhiError blitColorTargetToBackbuffer(
        const CtRhiRect& dirtyHint) noexcept override;
    CtRhiError present() noexcept override;
    CtRhiError readRenderTarget(CtRhiReadback& out) noexcept override;

    // --- capture (test surface) ---
    /// The vertices uploaded this frame (in submission order).
    const CtRhiVertex* capturedVertices(std::uint32_t& count) const noexcept;
    /// The draw commands of the last frame.
    const CtRhiDrawCmd* capturedDraws(std::size_t& count) const noexcept;
    /// CRC32 of the whole captured vertex stream (golden assertions).
    std::uint32_t capturedVertexCrc() const noexcept;
    /// Frame bookkeeping: how many begin/draw/end/present calls were made
    /// (drives the frame-contract and J2 tests).
    std::uint32_t beginFrameCount() const noexcept;
    std::uint32_t presentCount() const noexcept;

    // --- failure injection (section 7A) ---
    void failNextBeginFrame() noexcept;
    void failNextPresent() noexcept;
    void failNextCreateTexture() noexcept;
};
```

### 4A.3 `CtRenderDeviceRef`（CPU 参考设备）

```cpp
/// Reference device: software-rasterizes the SAME vertex stream the GPU
/// backend receives. This is what makes RHI1a's pixels verifiable without a
/// GPU (rev.2 复审 M9) and what RHI2 compares against.
class CtRenderDeviceRef final : public CtRenderDevice {
public:
    /// `target` is RGBA8 only (kRgba8Unorm); other formats -> kUnsupportedFormat.
    explicit CtRenderDeviceRef(const CtRhiSize& surfaceSize) noexcept;

    // --- CtRenderDevice (FULL surface API, section 4.6) ---
    CtRhiApi api() const noexcept override { return CtRhiApi::kRef; }
    bool supports(CtRhiFeature f) const noexcept override;
    CtRhiError attachSurface(const CtRhiSurfaceHandle& h) noexcept override;
    void detachSurface() noexcept override;
    CtRhiError resizeTarget(int w, int h) noexcept override;
    std::unique_ptr<CtRhiTexture> createTexture(
        const CtRhiTextureDesc& d, CtRhiError& err) noexcept override;
    std::unique_ptr<CtRhiBuffer> createBuffer(
        const CtRhiBufferDesc& d, CtRhiError& err) noexcept override;
    std::unique_ptr<CtRhiPipeline> createPipeline(
        const CtRhiPipelineDesc& d, CtRhiError& err) noexcept override;
    CtRhiError beginFrame(CtRhiTexture* colorTarget) noexcept override;
    CtRhiError uploadVertices(const CtRhiVertex* verts,
                              std::uint32_t count) noexcept override;
    CtRhiError uploadTexture(CtRhiTexture& tex, const CtRhiRect& region,
                             const void* pixels,
                             std::size_t bytesPerRow) noexcept override;
    void draw(const CtRhiDrawCmd* cmds, std::size_t count) noexcept override;
    CtRhiError endFrame() noexcept override;
    CtRhiError blitColorTargetToBackbuffer(
        const CtRhiRect& dirtyHint) noexcept override;
    CtRhiError present() noexcept override;

    /// Same shape as CtRhiReadback; storage owned by this device.
    CtRhiError readRenderTarget(CtRhiReadback& out) noexcept override;
};
```

**帧语义（rev.4 明确，N11 —— 否则 G1 的比对基准不一致）**

参考设备必须与 GPU 后端**同构**，否则两侧永远对不上：

| 项 | 定案（与 §5.0 一致） |
|----|----------------------|
| 持久性 | 颜色目标**跨帧保留**，不清屏（构造时清零一次） |
| `flush` 的作用域 | 只光栅化 `damage` 矩形内的像素，**矩形外保持原值** |
| scissor | 同 GPU：`damage` 矩形；越界像素丢弃 |
| 采样 | NEAREST + clamp-to-edge（与 GPU 同） |
| 混合 | 预乘 alpha：`dst = src + dst*(1-src.a)` |
| 清屏 | **无每帧清屏**；只有 `resizeTarget` / `attachSurface` 后清零 |
| `readRenderTarget` | 返回完整目标（不是 damage 区域） |

这样 `Ref` 与 `D3D11` 都满足"持久目标 + damage 局部更新"，G1 的逐像素比对才成立。

---

---

## 5. 帧契约（修正 rev.1 的 present 矛盾 C1 / M-C1）

### 5.0 定案：持久颜色目标 + 整目标 blit（rev.4 修正 rev.3 的设计错误）

**问题一（rev.2 引入）**：现代交换链（D3D11 flip model / `DXGI_SWAP_EFFECT_FLIP_*`）
的 backbuffer **内容不跨帧保留**。只按 damage 栅格化再 `Present()` 全链，未重绘区
就是未初始化内存。

**问题二（rev.3 的错误）**：rev.3 写"present 时把 damage 区域复制到 backbuffer" ——
**这解决不了问题一**。flip 之后 backbuffer 全片未定义，只拷 damage 仍然让其余部分
显示垃圾。**复制必须是整目标**。

**定案**：

> 1. `CtRhiPaintBackend` 持有**持久离屏颜色目标** `m_colorTarget`（surface 尺寸、
>    `kRgba8Unorm`、`renderTarget = true`），跨帧累积 —— 它是**权威图像**。
> 2. `flush(damage)` 把命令**只栅格化进 `m_colorTarget` 的 damage 区域**
>    （`beginFrame(m_colorTarget)` + `draw`）。damage 优化节省的是**栅格化与 draw
>    call**，这是它的真实价值。
> 3. `present(rect)` 先 `blitColorTargetToBackbuffer(dirtyHint = rect)`
>    **整目标拷贝**，再 `present()`。`rect` 只作为桌面合成器的脏矩形提示
>    （D3D11 `Present1` / DXGI `DirtyRect`），**绝不限制拷贝范围**。
>
> **拷贝源契约**（D3D11 后端）：`blitColorTargetToBackbuffer` 的拷贝源 =
> **最近一次 `beginFrame` 传入的颜色目标**（`lastTarget`，设备不延长其生命周期）；
> 源与交换链尺寸不匹配时返回 `kTargetSizeInvalid`（拒绝拷贝，不静默缩水）。

| 阶段 | 目标 | 拷贝内容 |
|------|------|----------|
| `flush(damage)` | `m_colorTarget`（scissor = damage） | — |
| `present(rect)` | `m_colorTarget` → backbuffer | **整目标**（rect 仅作 dirty hint） |
| `present()` | 交换链 | — |

因此：

- **G1 逐像素对比成立**：`colorTarget()` + `readRenderTarget` 读回的是**完整帧**，
  与 Ref / PixelBuffer 的完整缓冲逐像素比对（不是比 backbuffer）；
- **damage 优化依然有真实收益**：它减少 GPU 栅格化与 draw call；
- **J2 成立**：blit 或 present 任一步失败 → 返回 false → `CtBackingStore` 不写
  `kPainted`；
- **重试幂等**：`flush` 写入持久目标（同样命令 → 同样结果），`present` 是拷贝 +
  Present，均可安全重放。

**代价（明确登记）**：多一份 surface 尺寸的 RGBA 纹理（1920x1080 约 8.3 MB）。
这是 flip 模型的必然成本；UI2 的 PixelBuffer 后端本来也有等价的一份完整缓冲。

**为什么不用"全帧重绘"**：那会浪费掉 `markDamage` 与脏区合批的全部价值（P4 的核心
卖点）。持久目标 + 整拷是唯一同时保住"脏区优化"与"正确显示"的方案。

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
| `flush` | **`beginFrame(m_colorTarget)` → 上传 atlas patch → 翻译并分段 `uploadVertices` → `draw` → `endFrame`**（顺序见 §5.2） | **否** |
| `present(rect)` | 调设备 `present()`，`CtRhiError` → bool | **是（唯一一次）** |

**J2 契约因此成立**：`present()` 返回 false → `CtBackingStore` 不写 `kPainted`、不清 damage（UI2 §7.1 原语义）。`endFrame()` 只结束命令录制，**不**触碰交换链。

### 5.2 翻译与上传时序（rev.5：单一上传通道、单批、段内基址明确）

**三条硬约束（rev.4 违反其中两条）**：
1. 顶点缓冲**分段写、分段画** —— 65536 顶点是**每段**上限，不是整帧上限；
2. 上传只有**一条通道**：`device.uploadVertices` / `device.uploadTexture`
   （rev.4 同时存在 `CtRhiResourceUpdateBatch` 与设备直传，互相矛盾）；
3. **同时只能有一个在途批**：批键变化立即 `flushBatch()` 提交
   （rev.4 的 `m_batches[64]` 数组 + 立即 flush 模型重叠）。

```
flush(damage):
  1. m_vertexCount = 0; m_stats 计数清零; m_trace 记录 kFrameBegin
     device.beginFrame(m_colorTarget)          // 渲染目标 = 持久目标（必须先于上传）
     m_atlas.uploadPatches(device)             // 上一帧登记的字形 patch
  2. for cmd in pendingCmds:                   // 单遍
       需要 solid 批（fillRect）:
           if (批键 != (m_solidPipeline, nullptr)) -> flushBatch()
           startBatch(m_solidPipeline, nullptr, damage)
           appendQuad(...)                     // 颜色预乘
       需要 glyph 批（drawText，逐码点）:
           atlas.lookup(); miss -> atlas.ensure()（失败 -> glyphsSkipped++）
           if (批键 != (m_glyphPipeline, 该页纹理)) -> flushBatch()
           startBatch(m_glyphPipeline, 该页纹理, damage)
           appendQuad(...)
       if (m_vertexCount == kMaxVertices)      // 段满
           flushBatch()                        // 上传 + 绘制该段
  3. flushBatch()                              // 最后一段
  4. m_trace 记录 kFrameEnd
     device.endFrame()

flushBatch():
  device.uploadVertices(m_vertexScratch, m_vertexCount)   // DISCARD
  m_batch.firstVertex   = 0        // ← 段相对：每次 upload 都从 0 开始
  m_batch.vertexCount   = m_vertexCount
  device.draw(&m_batch, 1)         // 单批提交
  m_vertexCount = 0; m_stats.batches++; m_stats.drawCalls++
  m_trace 记录 kBatchFlush（原因：批键切换 / 段满）
```

**`firstVertex` 语义（rev.4 未定义，W5 遗留）**：段**相对**，每次
`uploadVertices()` 都把该段的顶点写到缓冲偏移 0（DISCARD 语义允许驱动重命名），
因此 `firstVertex` 恒为 0。不存在"跨段累计基址"，也就不需要跟踪缓冲游标。

**为什么顶点上传可以一帧多次**：`uploadVertices` 用 DISCARD（驱动可重命名缓冲），
且每次上传都紧接它的 draw 已被记录 —— 无 GPU 竞争。段数增加只是上传次数增加，
仍然是**零堆分配**。

**跨帧延迟上传（atlas patch）**：

| 时机 | 行为 |
|------|------|
| 帧 N：`atlas.ensure()` 插入新字形 | 该字形**本帧不绘制**（`glyphsSkipped++`），登记进 patch 列表（`Patch` 自带像素数据 + bytesPerRow） |
| 帧 N+1：`flush` 步骤 1 | `m_atlas.uploadPatches(device)` 上传上一帧的 patch → 该字形从帧 N+1 起正常绘制 |

**为什么接受这个权衡**：备选"帧内二次上传"要么需要缓存整帧顶点（与分段上传冲突），
要么翻译两遍（CPU 翻倍）。字形插入是**一次性事件**（每个 (font, cp) 一次），延迟一帧
在 UI 上不可见。这是**显式登记并有测试锁定**的语义。

**`flush()` 内的错误处置（rev.6 明确，W5 遗留）**

`flush` 是基类的 `void` 函数，无法返回错误；而 §6 要求 `beginFrame → draw → endFrame`
严格成对。因此：

| 失败点 | 行为 |
|--------|------|
| `beginFrame` 失败 | **不**调用 `endFrame`、不 `draw`；记 `stats().lastError`、trace `kDegraded`；本帧视为未绘制（`present` 将失败 → J2 生效） |
| `uploadVertices` / `uploadTexture` 失败 | 跳过该段（不 `draw` 该段），记 `lastError` + trace；继续后续段 |
| `draw` 失败 | 记 `lastError` + trace；继续（GPU 命令已记录） |
| `endFrame` 失败 | 记 `lastError` + trace `kDegraded`；`present` 将失败 |
| 任意失败累计后 | `present()` 返回 false → `CtBackingStore` 不写 `kPainted`、不清 damage → 下一帧重绘（幂等，§5.0） |

**绝不在失败后补调 `endFrame`**：那会破坏帧严格性（§6），且驱动侧状态未定义。

### 5.3 合批规则（修正 rev.1 的 scissor 误用 C2）

**事实**：UI2 的 clip/translate 在**记录期**已折算进 `CtPaintCmd` 坐标；`CtPaintCmd` **没有 clip 字段**（`ct_paint_cmd.h`）。因此：

| rev.1 的错误说法 | rev.2 定案 |
|---|---|
| "clip 作为 scissor 分组边界" | **scissor = `flush(damage)` 的单一矩形，整帧常量**（UI2 D2 单矩形脏区） |
| "scissor 交替 → draw 次数 = 段数" | 不适用（无 per-command scissor） |
| 切批键 = scissor | **切批键 = (管线, 纹理) 对**：solid 用 `m_solidPipeline` + 无纹理；glyph 用 `m_glyphPipeline` + **具体 atlas 页纹理**。两页 atlas 时同页连续段才能合并（rev.2 复审 MUST-6） |

**合批不变量（RHI1a 测试断言）**：
1. **同 (管线, 纹理) 连续段**合成 **1 次** draw；
2. 顶点数 = 6 × quad 数（矩形 1 quad；字形 1 quad/码点）；
3. solid ↔ textured 交替、**以及 atlas 页切换**处必须切批；
4. 顺序 = 记录顺序（不重排，UI 依赖 z 序）；
5. 顶点容量耗尽必须**中途切批**：不丢顶点、不分配。

> **UI8 W1-a 增量注记（权威规范见 docs/ui/20 rev.3 §2.3 / §6 偏差 #10）**：`CtPaintCmd` 追加 `hasClip` 与 `clip` 后，上表「无 per-command scissor」与切批键 `(管线, 纹理)` 在 UI8 下扩展为：几何命令仍在光栅层按 `cmd.clip ∩ surface` 裁剪（切批键不变），字形路径对 `hasClip=true` 的文本以 `cmd.clip ∩ surface` 作为该批次 scissor，切批键扩展为 `(管线, 纹理, scissor)`；空 clip 文本计入 `glyphsSkipped` 并跳过。合批不变量 1–5 在各自 scissor 段内保持成立，RHI1a 分段上传与 G1 逐像素一致性不变。

### 5.4 坐标与像素对齐契约（rev.1 缺失 M-5.4）

| 项 | 定案 |
|----|------|
| 输入坐标 | `CtPaintCmd` 设备像素整数（UI2 D3 已折算 translate） |
| 顶点坐标 | `float(x)`、`float(y)`，**无半像素偏移**（quad 覆盖 `[x, x+w) × [y, y+h)`） |
| 纹理坐标 | `u = 0..1`，**NEAREST** 采样，`uv = (px + 0.5) / size` |
| Y 方向 | 统一 **Y 向下**（与 UI2 一致）；D3D11 视口直接匹配。OpenGL 的精确写法见 **12 §6.1**（投影取 `ndc.y = 2y/h - 1`，使 UI y ≡ GL 窗口 y；读出路径零翻转，窗口坐标中整幅镜像由 RHI5 present 处理） |
| 视口 | `(0,0,surfaceW,surfaceH)`；scissor = damage rect |
| DPI | 首版 1:1；尺寸变化走 §5.5 的单一入口 `resizeSurface`（**不**直接调设备 `resizeTarget`） |

### 5.5 启动时序与 resize（rev.5：消除 init/resize 循环依赖）

**问题**：rev.4 同时写了"启动顺序 = attachSurface → resizeSurface → init()"和
"resizeSurface 重建 m_colorTarget"（而 m_colorTarget 是 init() 才创建的）——
两者循环依赖。

**定案：init() 先建资源，resize 只能在其后**：

```
启动（owner，UI 线程，全部显式调用）：
  1. backend.init()                      // 建 m_colorTarget（用构造时的 surfaceSize）
     if (!backend.isReady()) -> 降级 PixelBuffer（G6）
  2. device.attachSurface(windowHandle)  // 设备侧窗口绑定
  3. backend.resizeSurface(w, h)         // 可选：尺寸与构造时不同才需要
```

**规则**：

| 场景 | 行为 |
|------|------|
| `resizeSurface` 在 `init()` 之前调用 | **no-op**：只记录待用尺寸（`m_pendingSize`），返回 `kOk`；`init()` 用该尺寸建目标 |
| `resizeSurface` 在 `init()` 之后调用 | 重建 `m_colorTarget` + `device.resizeTarget` |
| `init()` 失败 | `isReady() == false`，后续 `resizeSurface` 仍是 no-op（保持 inert） |

**实现要点**：`init()` 使用 `m_pendingSize` 若已设置，否则用构造时传入的尺寸。这样
两条路径顺序都成立，没有循环依赖。

```
resizeSurface(w, h):
  m_pendingSize = {w, h};
  if (!m_ready) return CtRhiError::kOk;        // 未 init：仅记录，稍后生效
  device.resizeTarget(w, h);                   // 重建设备目标/交换链
  重建 m_colorTarget（新尺寸，内容未定义）
  // 必须整帧重绘一次（见下）

窗口尺寸变化（运行期）
  -> owner: backend.resizeSurface(newW, newH)
     if (!backend.isReady()) -> 降级 PixelBuffer
     标记整个窗口 damage（新目标内容未定义）
```

**契约**：
- 不得在 `flush`/`present` 内部隐式 resize；
- 必须与 `flush`/`present` 同线程（UI 线程）；
- 失败 → `kDegraded` trace + `isReady() == false` → owner 降级；
- `size()` 在未 init 时返回 `{0,0}`，painter 拒绝会话（与 UI2 零尺寸拒绝一致）；
- resize 后必须整帧重绘一次（新目标内容未定义，与 §5.0 的 flip 问题同源）；
- RHI 不订阅窗口事件（不引入平台事件耦合）。

**已删除**：rev.3 的 `store.onSurfaceResized(...)` —— `CtBackingStore` 无此成员
（已核实 `src/ui/ct_backing_store.h`）。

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
| 每帧上传 | 0 | 直接调 `device.uploadVertices/uploadTexture`（无 batch 对象，§4.4） |
| **首次新字形** | 1 次光栅化 + 1 次小区域上传 | 非热路径（每 (font, cp) 一次），§7.3 |

### 7.2 容量（按顶点，不按命令）

```
kMaxVertices = 65536
20 B/vertex  ->  1.25 MB / backend
```

**为什么与 `kMaxPaintCmds` 无关**：一条 `drawText` 产生 `6 × 字符数` 顶点；按 `8192 × 6` 推算，一个文本帧立即溢出（rev.1 C8）。

**atlas 暂存块（W3 补齐预算）**：`kMaxPatchesPerFrame(8) x kMaxGlyphPixels`。
首版按 64x64 单字形上限估算 = 8 x 4096 B = 32 KB（不是 §7.2 的 1.25 MB 量级，
但必须计入总预算）。实际字形远小于该上限；超过上限的字形不缓存（走跳过路径）。

**多窗口**：每窗口 × 每后端常驻 1.25 MB；32 位进程下 4 窗口 = 5 MB（可接受）；更紧时按 surface 分级（演进点）。

**超限**：顶点耗尽 → **中途 `flushBatch()` 续批**（零分配，代价是 draw 数上升），`stats().batches++`。

### 7.3 允许的分配（明确界定）

- atlas 首次插入字形（平台 rasterizer 内部可能临时分配）；
- atlas 页满时的**页扩容/重建**（§7.4）；
- **init() 期**一次性分配（`m_vertexScratch`、`m_colorTarget`、两条管线、atlas 页纹理；**无上传批**）。ctor 零分配；流式顶点缓冲由**设备**持有（§4.6）。

以上**不在**逐帧热路径。

### 7.4 atlas 满的处理（修正 rev.1 不可实现的"回退 CPU" M3）

GPU 后端没有 CPU 表面，**无法"回退到 CPU 文本"**（rev.1 错误）。

| 优先级 | 策略 |
|--------|------|
| 1 | **第二页 atlas**（`kMaxPages = 2`），绘制时按页切批 |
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

**Stats 生命周期（rev.4 明确，W4/W9）**

| 字段组 | 何时重置 | 说明 |
|--------|----------|------|
| `frameSeq` | 永不（只增） | 单调递增，跨帧标识 |
| `drawCalls`/`vertices`/`batches` | `flush()` 开始处 | **本帧**计数 |
| `atlasHits`/`atlasMisses`/`glyphsSkipped` | `flush()` 开始处 | 本帧统计 |
| `lastError` | **不**在 flush 重置 | 保留最近一次错误，直到被新错误覆盖；`present()` 失败后仍可读 |

`trace()` 的环**永远不随帧重置** —— 它是跨帧时间线（AGENTS.md 原则 2 的价值
就在于此）。`flush()` **不**调用 `clear()`（rev.4 的 §5.2 步骤 1 曾写 clear，
与"跨帧时间线"自相矛盾）。需要干净基线的测试显式调用 `trace().clear()`；需要
保留历史时先 `copyOut()` 取走。环满时丢弃最旧记录（`kCapacity = 256`），绝不分配。

**失败注入（G6 可测性，NullDevice 提供）**：

```cpp
void failNextBeginFrame() noexcept;
void failNextPresent() noexcept;
void failNextCreateTexture() noexcept;
```

使 J2（present 失败不写 kPainted）、降级、错误传播都能在 `rhi_tests` 覆盖，**不依赖真窗口**（补 RHI3 验收缺口）。

---

## 7B. Trace 契约（rev.2 复审 M8：计数器不等于 trace）

`Stats` 是**本帧快照**；`CtTrace` 是**跨帧时间线**。两者都要，职责不同：

| 通道 | 用途 | 生命周期 |
|------|------|----------|
| `CtRhiPaintBackend::Stats` | 单帧计数，测试直接断言 | 每帧清零（`frameSeq` 递增） |
| `CtRhiTrace` | 跨帧事件环，诊断/回归定位 | RAII，容量 `kRhiTraceCapacity = 256` |

**依赖**：`crisp_rhi` 链接 `crisp::event`（已通过 `crisp::ui` PUBLIC 传递）。记录类型独立（事件相位不适用）。

> rev.7 修正：本环**不是 lock-free**，而是 **UI 线程专用**（与 §6 一致：绘制固定在 UI 线程）。无锁是因为单线程访问，不是因为做了并发保护——措辞按实现纠正。

```cpp
namespace crisp::rhi {

/// RHI phases, one per observable transition (mirrors the event system's
/// phase-enum discipline: a closed enum, no int magic).
enum class CtRhiPhase : std::uint8_t {
    kFrameBegin = 0,
    kFrameEnd,
    kBatchFlush,        ///< why: pipeline/texture switch or capacity
    kAtlasMiss,         ///< a glyph was rasterized this frame
    kAtlasFull,         ///< all pages full -> glyph skipped
    kGlyphSkipped,      ///< rasterizer returned false (unsupported)
    kRasterizerThrew,   ///< the exception boundary caught something
    kPresent,           ///< present succeeded
    kPresentFailed,
    kDegraded,          ///< init/resize failed -> backend inert
    kSurfaceResized,
    kResourceCreated,
};

struct CtRhiTraceRecord {
    CtRhiPhase phase = CtRhiPhase::kFrameBegin;
    std::uint64_t frameSeq = 0;
    std::uint32_t aux0 = 0; ///< phase-specific (batch index / glyph count)
    std::uint32_t aux1 = 0; ///< phase-specific (error code / page index)
};

/// Bounded lock-free ring (same discipline as CtTrace): records are
/// dropped-oldest on overflow, never allocated per record.
class CtRhiTrace {
public:
    static constexpr std::size_t kCapacity = 256;
    void record(CtRhiPhase phase, std::uint64_t frameSeq,
                std::uint32_t aux0 = 0, std::uint32_t aux1 = 0) noexcept;
    std::size_t copyOut(CtRhiTraceRecord* out, std::size_t capacity) const noexcept;
    std::size_t size() const noexcept;
    void clear() noexcept;
};

} // namespace crisp::rhi
```

**验收用例（RHI1a/1b）**：
- solid/glyph 交替一帧 → trace 中 `kBatchFlush` 记录数 == `Stats::batches`；
- 注入抛异常的 rasterizer → 有 `kRasterizerThrew` + `kGlyphSkipped`，进程不终止；
- 注入 `failNextPresent` → 有 `kPresentFailed`，且 `Stats::lastError == kSwapChainFailure`；
- atlas 满 → 有 `kAtlasFull`，`Stats::glyphsSkipped` 同步增加；
- `init()` 失败 → 有 `kDegraded`，之后 `size() == {0,0}`。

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
| **atlas（stub）** | **抛出型 stub** | 注入 `rasterize()` 抛异常的 stub → 进程不终止、`glyphsSkipped++`、`flush` 正常返回（§4.5 异常边界） |
| **atlas** | 预乘/采样 | stub 覆盖率 0..255 → 顶点色 `textColor × coverage` 预乘；混合 `ONE / ONE_MINUS_SRC_ALPHA` |
| **Ref 设备** | 参考光栅 | 顶点流软件光栅化 → 与 PixelBuffer 对**实心矩形**树逐像素一致 |
| **D3D11 离屏** | 像素一致 | 仅不透明实心填充的控件树 → 与 Ref 逐像素相同（RHI2） |
| **D3D11 窗口** | 冒烟 + resize | present 成功；`resizeTarget` 后重绘正确 |
| **OpenGL 离屏** | 像素一致 | 同 D3D11（RHI4） |
| **Null** | present 失败后重试幂等 | failNextPresent -> damage 保留 -> 下次 flush+present 成功；
|  |  | 持久目标内容不变（§5.1 幂等契约） |
| **Null** | 脏区重绘保留未触及像素 | 先画满帧，再只 flush 一个小 damage -> 读回的目标里
|  |  | damage 外像素与上一帧相同（§5.0） |
| **Null** | 文本帧容量可达性 | 8192 条多字符 drawText -> **无顶点丢失**（分段上传，
|  |  | 每段 <= kMaxVertices）、`batches` 增多、分配为 0（§5.2） |
| **Null** | 整目标 blit | flush 一小块 damage 后 present -> 设备收到**整目标** copy
|  |  | 调用（`blitColorTargetToBackbuffer`），dirtyHint == damage（§5.0） |
| **Null** | 单批不变量 | 任意帧内 `draw` 调用次数 == `Stats::batches`（同时只有一个在途批） |
| **Null** | init 失败 -> inert | 注入 createTexture 失败 -> isReady() 为 false、size() 为 {0,0}、
|  |  | flush/present 返回 false、有 kDegraded trace |
| **Null** | resizeSurface | 调用后目标尺寸变化；失败 -> inert + 不产生 kSurfaceResized |
| **Null** | trace 通道 | solid/glyph 交替 -> kBatchFlush 记录数 == Stats::batches |
| **Null** | beginFrame 失败 | 注入失败 -> 不调 endFrame、不 draw；`lastError` 置位、
|  |  | trace 有 `kDegraded`；`present()` 返回 false（§5.3 错误表 + J2） |
| **Null** | 段上传失败 | 注入 uploadVertices 失败 -> 其余段仍绘制、`lastError` 置位，
|  |  | **且 `present()` 返回 false**（§5.3 末行：任意失败 -> present 失败 -> J2 保留 damage） |
| **Null** | 顶点缓冲归属 | 后端成员表无顶点缓冲字段；整帧 draw 的顶点全部来自 device 的流式缓冲（§4.6 所有权契约） |
| **atlas** | 跨页 patch | 一帧新字形落在两页 -> patchCount()==2、两个 Patch 都上传 |
| **Ref** | createTexture 格式校验 | 请求非法格式 -> `kUnsupportedFormat`（`readRenderTarget` 无格式入参，rev.7 修正原用例） |
| **Ref** | 持久性 / damage 语义 | 画满帧 -> 只 flush 小块 damage -> damage 外像素不变；
|  |  | 与 D3D11 的持久目标同构（§4A.3 帧语义表） |
| **Null** | atlas 跨帧延迟上传 | 帧 N 新字形当帧不绘制（glyphsSkipped++）、帧 N+1 正常绘制（§5.2） |
| **CI 无 GPU** | SKIP | 见 §8.1 |

### 8.1 无 GPU 环境的 SKIP 机制（rev.1 只有文字 M10）

```cmake
option(CRISP_RHI_D3D11 "Register the D3D11 backend and test target" ON)
option(CRISP_RHI_OPENGL "Register the OpenGL backend and test targets" ON)
```

- 两个选项受 `if(WIN32)` 守卫；非 Win32 上不注册 GPU 目标。CI 可显式传
  `-DCRISP_RHI_D3D11=OFF -DCRISP_RHI_OPENGL=OFF` 让意图可判定（文档清理项：旧稿的
  `CRISP_GPU_TESTS` 是漂移命名，按 §20-D11 不再使用）；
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
target_link_libraries(crisp_rhi PUBLIC crisp::ui) # also brings crisp::event
                                                  # (CtRhiTrace reuses its
                                                  #  lock-free ring design)
# Core TUs must stay platform-free (section 9): assert it at compile time
# with a deliberate #error in those headers when the macro is set.
# NOTE: the definition is applied ONLY to the core sources below - never
# to the d3d11/gl sources, which legitimately include platform headers
# (rev.3 applied it to the whole target and contradicted itself).
set_source_files_properties(
    ct_glyph_atlas.cpp ct_rhi_paint_backend.cpp
    ct_render_device_ref.cpp null/ct_render_device_null.cpp
    PROPERTIES COMPILE_DEFINITIONS CRISP_RHI_NO_PLATFORM)

if(WIN32)
    target_sources(crisp_rhi PRIVATE d3d11/ct_render_device_d3d11.cpp)
    # d3dcompiler supplies D3DCompile (section 9A compiles the two
    # built-in shaders at init; failure -> kDeviceCreationFailed).
    target_link_libraries(crisp_rhi PRIVATE d3d11 dxgi d3dcompiler)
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

**D3D11 管线复用**：`createPipeline` 复用 `create()` 期编译的两条内建着色器
（`m_impl->solidVs/Ps`、`glyphVs/Ps`），复用路径对共享对象 `AddRef()` 一次
（引用计数归管线所有，设备析构后管线仍可安全持有）——所有权手法见
`ct_render_device_d3d11.cpp` createPipeline。

---

## 10. 决策日志（RHI-D1–Dn）

| 编号 | 裁决 | 结论 | 依据 |
|------|------|------|------|
| RHI-D1 | 第三方 RHI | **否**，自研 | 零框架依赖 |
| RHI-D2 | 着色器策略 | **内置固定着色器**（2 个），不引入 glslang/DXC | 只有 2 条绘制路径 |
| RHI-D3 | 首版后端 | **Null + Ref + D3D11**，OpenGL 次之 | D3D11 覆盖目标平台 |
| RHI-D4 | 合批粒度 | **切批键 = (管线, 纹理) 对**（见 RHI-D19）；scissor = 整帧 damage 常量（**UI8 W1-a 扩展见 §5.3 增量注记 / docs/ui/20 偏差 #10**） | `CtPaintCmd` 无 clip 字段（C2）；UI8 追加 clip 后按命令裁剪 |
| RHI-D5 | 文本路径 | **glyph atlas quad**；页满 → 跳过 + 计数（**不回退 CPU**） | GPU 无 CPU 表面（C-Fix） |
| RHI-D6 | alpha 模型 | **预乘 alpha 不变量**，`ONE/ONE_MINUS_SRC_ALPHA` | 否则边缘发黑 |
| RHI-D7 | 顶点容量 | **按顶点 `kMaxVertices=65536`**（1.25 MB），超限中途切批 | 文本 6 顶点/字形（C8） |
| RHI-D8 | 资源所有权 | 工厂返回 `unique_ptr`，设备无注册表 | QRhi + P5 |
| RHI-D9 | 错误模型 | **`CtRhiError` + 返回值**，异常不跨边界；不复用 `CtResult<T>` | 与事件/线程一致 |
| RHI-D10 | 跨线程录制 | **不做**（无 DDL） | 线程规则显式 |
| RHI-D11 | 与 `CtPaintBackend` 关系 | **新增实现**，5 个虚方法签名零改动 | G4 |
| RHI-D12 | sRGB | **RHI7 已落地**：`kRgba8UnormSrgb = 2`，写入前显式 CPU 编码 + UNORM 存储/readback；旧 G1 仍只约束 `kRgba8Unorm`，G1-sRGB 独立（docs/ui/15 `DEPLOYED_OK`） | 逐像素对齐，且不把混合语义交给驱动 |
| RHI-D13 | `alpha < 255` | **RHI 语义扩展**，不参与 G1 | PixelBuffer 无混合（C9） |
| RHI-D14 | present 归属 | **`present()` 唯一 Present 点**；`endFrame` 不碰交换链 | J2 依赖返回值（C1） |
| RHI-D15 | 上传时序 | **翻译边分段上传（uploadVertices / uploadTexture）-> draw -> endFrame**；无 batch 对象 | 分段上传 + 单一通道（§5.2） |
| RHI-D16 | 交换链归属 | **RHI 平台设备后端**，`resizeTarget` 重建 | 修正非目标表述（C5） |
| RHI-D18 | 权威图像存储 | **持久离屏 m_colorTarget**（surface 尺寸）：flush 只重绘 damage；present 时 **blit 整目标**到 backbuffer，`rect` 仅作 Present1 dirty hint | 交换链不跨帧保留内容；也是 G1 的比对载体（§5.0） |
| RHI-D19 | 切批键完整定义 | **(管线, 纹理)** 对；两页 atlas 按页切批（**UI8 W1-a 字形路径扩展为 (管线, 纹理, scissor)**） | §5.3 |
| RHI-D20 | 后端构造失败通道 | **两阶段**：ctor 无失败 + init() 返回 CtRhiError；失败后 inert | ctor 无法返回错误码（§4.7） |
| RHI-D21 | resize 触发者 | **应用窗口驱动层显式调用** resizeSurface + attachSurface；RHI 不订阅窗口事件 | G4 + §13#6（§5.5） |
| RHI-D22 | trace 粒度 | Stats（单帧计数）+ CtRhiTrace（跨帧 12 相位环）并存 | 计数器不等于 trace（§7B） |
| RHI-D17 | 光栅化职责 | **`CtGlyphRasterizer` 纯接口**，平台实现 | atlas 核心层零平台依赖（C4） |

---

## 11. 里程碑与验收

| 里程碑 | 内容 | 验收（每步自证） |
|--------|------|------------------|
| **RHI0** | 本方案 + 架构审查 | `READY_FOR_CODING` |
| **RHI1a** | `ct_rhi_types.h` + `CtRenderDevice` 接口 + **NullDevice（顶点快照）** + **Ref 设备** + `CtRhiPaintBackend` 的**实心路径** + `CtRhiTrace` | 几何级断言（坐标/预乘色/UV）；1000 矩形 1 draw；**容量中途切批**（注入段容量）；**零分配**（operator new 计数）；失败注入（beginFrame/present/createTexture/uploadVertices）；**Ref vs PixelBuffer 实心树逐像素一致** |
| **RHI1b** | `CtGlyphRasterizer` 接口 + stub + `CtGlyphAtlas`（两页）+ 文本批 | atlas 缓存/页满/预乘采样；文本批 UV 落在 cell 内；`glyphsSkipped` 可观测 |
| **RHI2** | D3D11 设备（离屏 → 读回） | `rhi_pixel_compare`：D3D11 vs Ref 逐像素一致（仅不透明实心） |
| **RHI3** | D3D11 窗口 present + `resizeTarget` | 真实窗口冒烟；present 失败 → J2（逻辑已由 Null 注入用例覆盖） |
| **RHI4** | OpenGL 设备 | 同 RHI2（跨后端一致）；**权威规范见 [12-rhi4-opengl-architecture.md](./12-rhi4-opengl-architecture.md)**（离屏 only；投影方向/loader 清单/`kUnsupportedOperation` 以 12 为准） |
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
| 32 位地址空间 | atlas + 多窗口 | atlas 两页 512x512 x2 = 512 KB；总预算 < 8 MB |
| 无 GPU CI | 测试红 | `CRISP_RHI_D3D11=OFF` / `CRISP_RHI_OPENGL=OFF` 不注册 + 77 skip（§8.1） |

---

## 13. 开放问题（Open Questions）

| # | 问题 | 倾向方案 | 裁决点 |
|---|------|----------|--------|
| 1 | atlas R8 的采样过滤 | 首版 **NEAREST** + 1px padding；LINEAR 留 RHI5 | RHI1b 编码前 |
| 2 | atlas 页数 | `kMaxPages = 2`（512² × 2） | RHI1b |
| 3 | `fontMetrics` 实现来源 | **`CtGlyphRasterizer::metrics`**（真实度量） | RHI1b |
| 4 | MSAA | 首版**否** | RHI5 |
| 5 | D3D11 立即 vs 延迟上下文 | **立即上下文** | RHI2 |
| 6 | `CtBackingStore` 与 RHI 边界 | 前者不感知 RHI；RHI 自持 present | ✅ 定案（RHI-D14） |
| 7 | 多窗口顶点缓冲共享 | 首版每后端独立 | RHI6 已落地：一设备多目标 + 共享 VB（docs/ui/14，`DEPLOYED_OK`） |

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
| M10 | CI 无 GPU skip 只有文字 | `CRISP_RHI_*` 选项 + 77 | §8.1 |
| M11 | `noexcept` 返回 `unique_ptr`（terminate） | nullptr + `CtRhiError&` | §4.1 |
| M12 | 无统一失败通道 | 统一 `CtRhiError` | §4.1, RHI-D9 |
| M13 | 缺着色器来源与 GL 函数表策略 | §9A | §9A |
| M14 | G3 "O(1) draw" 过强 | 改为"同管线段数"，纯实心帧 1 | §1.1 |

---

## 16. 修订记录（rev.2 -> rev.3）

rev.2 复审结论：18 项中 15 项已解决，3 项部分解决，另发现 1 个**新的架构级缺口**。

| # | rev.2 缺陷 | rev.3 修订 | 位置 |
|---|-----------|-----------|------|
| N1 | **脏区 present x 交换链不保留内容**：只按 damage 栅格化再 Present 全链 -> 未重绘区为垃圾；G1 也没有载体 | **新增 §5.0**：持久 m_colorTarget 为权威存储；flush 只重绘 damage 到它，present 把 damage 区域 blit 到 backbuffer。RHI-D18 | §5.0 |
| N2 | trace 只有散文，无类型/阶段/依赖 | **新增 §7B**：CtRhiPhase（12 项闭合枚举）+ CtRhiTraceRecord + CtRhiTrace（256 环）+ 5 条验收用例 | §7B |
| N3 | CtGlyphAtlas / NullDevice / Ref 无声明 | **新增 §4A**：三者完整声明 | §4A |
| N4 | 后端 ctor 无错误通道（与 G6 冲突） | **两阶段构造**：init() 返回 CtRhiError，失败 -> inert。RHI-D20 | §4.7 |
| N5 | resize 触发者未定 | **新增 §5.5**：应用窗口驱动层显式调用；不改基类接口。RHI-D21 | §5.5 |
| N6 | 切批键只有管线，两页 atlas 下不完整 | 改为 **(管线, 纹理)**；G3/不变量同步。RHI-D19 | §1.1, §5.3 |
| W1 | readRenderTarget 返回 bool，kReadbackUnsupported 成死值 | 改为返回 CtRhiError | §4.6 |
| W2 | CMake 未链 d3dcompiler（§9A 要用 D3DCompile） | 补 d3dcompiler | §9 |
| W3 | 成员表缺 m_vertexScratch / m_batches / m_vertexCount | 补齐 + kMaxBatchesPerFrame 定容 | §4.7 |
| W4 | Stats 每帧清零语义未写 | §7B 明确：Stats 每帧清零、frameSeq 递增 | §7B |
| W5 | 文本帧可达性无测试 | §8 新增 8192 条 drawText 用例 | §8 |
| S1 | 跨页 patch 需多矩形 | Patch 列表（kMaxPatchesPerFrame = 8） | §4A.1 |
| S2 | Ref 输出契约未声明 | 仅 RGBA8 + NEAREST + clamp-to-edge | §4A.3 |

---

## 17. 修订记录（rev.3 -> rev.4）

rev.3 复审结论：N3/W1/W2/W3 已解决；N1/N4/N5/N6/N2/W4/W5/S1/S2 仅部分解决；
**N8 指出 rev.3 的修复方案本身有设计错误**；另新增 N7/N9/N10/N11/N12 五项。

| # | rev.3 缺陷 | rev.4 修订 | 位置 |
|---|-----------|-----------|------|
| N8 | **damage-only 复制到 backbuffer 解决不了 flip 语义**（修复方案本身错误） | **复制改为整目标**：`blitColorTargetToBackbuffer(dirtyHint)` 整拷，rect 仅作 `Present1` dirty hint。damage 优化的收益改由"减少栅格化/draw"体现 | §5.0 |
| N7 | 设备接口无目标切换、无 blit | 新增 `beginFrame(CtRhiTexture* colorTarget)`、`blitColorTargetToBackbuffer(CtRhiRect dirtyHint)`、`uploadVertices`、`uploadTexture`；后端暴露 `colorTarget()` | §4.6, §4.7 |
| N12 | trace 无宿主 | `CtRhiPaintBackend` 增 `CtRhiTrace m_trace` + `trace()` 访问器 | §4.7 |
| N9 | ctor `noexcept` 内做大块分配（OOM terminate） | **ctor 零分配**（只存引用/尺寸），scratch 与资源全部移入 `init()` | §4.7 |
| N10 | `startBatch(bool, CtRhiRect)` 无法表达纹理 | 改为 `startBatch(CtRhiPipeline&, CtRhiTexture* pageTexture, uint8 pageIndex, CtRhiRect)` | §4.7 |
| N1 | 持久目标方向对但接口缺失 | 见 N7/N8：接口齐备 + 整目标 blit | §5.0 |
| N4 | 两阶段成立但 ctor 仍可能 terminate | 见 N9 | §4.7 |
| N5 | resize 触发者定案但引用不存在的 API | **删除** `store.onSurfaceResized`（已核实不存在）；`resizeSurface` 定为唯一入口，内部封装 `device.resizeTarget` | §5.5 |
| N6 | 切批键定案但与私有方法不一致 | 见 N10；§5.3 不变量同步为 (管线, 纹理) | §5.3 |
| N11 | Ref 帧语义未定 -> G1 基准不一致 | 新增 Ref 帧语义表：持久、不清屏、damage 局部、NEAREST、预乘、resize 后清零 | §4A.3 |
| W4/W9 | Stats 清零时机与 lastError 生命周期未定 | 新增 Stats 生命周期表 | §7A |
| W5 | 8192 文本命令与单缓冲矛盾 | **§5.2 改为分段上传/分段绘制**（`uploadVertices` 每段一次，DISCARD 语义） | §5.2 |
| W6 | `CRISP_RHI_NO_PLATFORM` 覆盖整个 target（含 d3d11） | 改为 `set_source_files_properties`，只作用于 4 个核心源 | §9 |
| W7 | §5.2 单 patchRect | 改为 atlas patch 列表 + 跨帧延迟上传 | §5.2 |
| W8 | 引用不存在的 `onSurfaceResized` | 已删除 | §5.5 |
| S1 | 跨页 patch 多矩形 | `kMaxPatchesPerFrame = 8`，与 §5.2 一致 | §4A.1, §5.2 |
| S2 | Ref 输出契约 | 见 N11（完整帧语义表） | §4A.3 |
| S4 | atlas 页常量命名不一 | 统一为 `kMaxPages` | §4A.1, §7.4, §13 |

**新增的关键权衡（显式登记）**：atlas 新字形**当帧不绘制**、下一帧起生效（§5.2"跨帧
延迟上传"）。备选（帧内二次上传）会要求缓存整帧顶点或翻译两遍，与此处的分段上传
冲突。这是可观测且可测试的语义，不是隐性缺陷。

---

## 18. 修订记录（rev.4 -> rev.5）

rev.4 复审结论：N8/N10/N11/N12/N6/W4/W9/S2/W6/W7/S4/G4 已解决；
N1/N2/N4/N5/W5/S1 部分解决；另指出 7 项会导致 **RHI1a 直接编码失败**的矛盾。

| # | rev.4 缺陷 | rev.5 修订 | 位置 |
|---|-----------|-----------|------|
| R1 | `beginFrame` 签名与 Null/Ref 声明不一致，且缺 3 个新 override | 统一 `beginFrame(CtRhiTexture*)`；Null/Ref 补齐 `uploadVertices`/`uploadTexture`/`blitColorTargetToBackbuffer` | §4.6, §4A.2, §4A.3 |
| R2 | RHI-D18 仍写"damage 区域 blit" | 重写为"**整目标 blit**，rect 仅 dirty hint" | §10 |
| R3 | `CtRhiResourceUpdateBatch` 与设备直传双通道 | **删除该类型**；设备方法为唯一通道 | §4.4, §7.1, §5.2 |
| R4 | trace 生命周期自相矛盾 | **永不随帧 clear**；测试显式 clear；环满丢最旧 | §7A, §5.2 |
| R5 | init/resize 循环依赖 | init 前 resize 为 no-op（记 `m_pendingSize`）；顺序 init -> attach -> resize | §5.5 |
| R6 | atlas patch 通道双定义、Patch 无像素 | `Patch` 带 `pixels`+`bytesPerRow`；唯一入口 `atlas.uploadPatches(device)` | §4A.1, §5.2 |
| R7 | `init() noexcept` 内分配失败仍 terminate | `new (std::nothrow)` / catch `bad_alloc` -> `kOutOfDeviceMemory` | §4.7 |
| W1' | `m_batches[64]` 与即时 flush 重叠 | 改为单个 `m_batch`；不变量 `draw 次数 == Stats::batches` | §4.7, §8 |
| W2' | 段内 `firstVertex` 未定义 | **段相对，恒为 0**（DISCARD） | §5.2 |
| S1' | `pageIndex` 与纹理指针重复 | 删除 `pageIndex` | §4.7 |

---

## 19. 修订记录（rev.5 -> rev.6）

rev.5 复审结论：**只剩 1 项阻断（M1）**，其余为同批文档修正与非阻塞补注。

| # | rev.5 缺陷 | rev.6 修订 | 位置 |
|---|-----------|-----------|------|
| M1 | **顶点缓冲身份双源**：`uploadVertices` 无 buffer 参数、`CtRhiDrawCmd::vertexBuffer` 要求一个指针、后端又持有 `m_vertexBuffer`，三处无法闭合，`flushBatch()` 写不出合法 draw cmd | 采用方案 (a)：**流式顶点缓冲归设备**。删除 `CtRhiDrawCmd::vertexBuffer` 字段与后端的 `m_vertexBuffer` 成员；`uploadVertices` 注释明确 buffer 由设备以 `{kMaxVertexBufferBytes, dynamic=true}` 创建、永不外露 | §4.4, §4.6, §4.7 |
| M2 | §7.3 仍写"后端构造期一次性分配（…上传批）" | 改为"**init() 期**一次性分配（scratch / colorTarget / 管线 / atlas 页），无上传批；流式顶点缓冲归设备" | §7.3 |
| W1 | §5.1 与 §5.2 的上传/beginFrame 顺序不一致 | §5.1 行改写为与 §5.2 完全一致的顺序（beginFrame → atlas patch → 分段上传 → draw → endFrame） | §5.1, §5.2 |
| W2 | §5.5 说 init 用"ctor 尺寸"，但成员表无该字段 | 新增 `m_surfaceSize`（ctor 保存），`m_pendingSize` 为其覆盖值 | §4.7 |
| W3 | atlas 暂存像素的容量与归属未定义 | 明确：atlas 持有**预分配**暂存块（`kMaxPatchesPerFrame x kMaxGlyphPixels`，首版约 32 KB），在 `initPages()` 分配，帧路径零分配 | §4A.1, §7.2 |
| W4 | `uploadPatches()` 后置条件未定义 | 明确：成功则内部 `clearPatches()`；失败则**保留**以便下帧重试 | §4A.1 |
| W5 | `flush()` 内各调用失败的处置未定义 | 新增错误处置表：`beginFrame` 失败**不补调 endFrame**、不 draw；段上传失败只跳过该段；累计失败使 `present` 失败（J2 → 下帧重绘，幂等） | §5.3 |
| W6 | §2.1 对照表把 QRhi 批量上传记为"✅ 采用" | 该行在 rev.5 已随类型删除；现记为"**部分采用**：只取语义，不建 batch 对象" | §2.1 |
| S1b | `CtRhiDrawCmd::vertexBuffer` 保留但恒被忽略 | 已随 M1 **删除字段**（类型即契约） | §4.4 |

---

## 20. 修订记录（rev.6 -> rev.7，RHI1a 实现回写）

RHI1a 的代码审查发现 12 处"代码对、文档该改"的偏差，本节按实际情况回写，
避免文档继续充当错误来源。

| # | rev.6 说法 | rev.7 修正 | 原因 |
|---|-----------|-----------|------|
| D1 | §11 RHI1a 验收含"切批（solid ↔ textured 交替）" | **移到 RHI1b** | RHI1a 无文本路径（`kDrawText` 只计数跳过），该分支端到端不可触发；1a 的批键由单元级用例覆盖 |
| D2 | §9 用 `#error` 做编译期分层断言 | **改为 CI grep 白名单** | `ct_rhi_paint_backend.cpp` 合法 include `ui/*` 且共享同一宏，`#error` 会误伤它 —— 方案本身自相矛盾 |
| D3 | §4.1 `CtRhiDeviceDesc` 无 `surfaceSize` | **已补**（实现需要） | 设备创建必须有初始尺寸 |
| D4 | §4.1 `CtRhiReadback` 无 `bytesPerRow` | **已补** | 逐行读取需要步长 |
| D5 | `CtRhiError` 无 `kNotInitialized` | **已补**；并明确它**兼表线程违约** | 枚举缺一个常用失败态；新增独立 `kThreadViolation` 留待后续（避免破坏已提交的测试断言） |
| D6 | §7B ring 称"lock-free" | **改为 UI 线程专用** | 实现是单线程无锁访问，不是并发保护；措辞须与实现一致 |
| D7 | §7B/§5.5 init/resize 失败记 `kDegraded` | **已落地**（实现补齐） | 可观测性不能只写在文档里 |
| D8 | §8 "Ref 请求 R8 得 `kUnsupportedFormat`" | **改为 `createTexture` 格式校验** | `readRenderTarget` 无格式入参，原用例不可实现 |
| D9 | §9 文件清单缺 `ct_rhi_trace.h` / `ct_rhi_types.cpp` / `ct_render_device_factory.cpp`；§4.7 方法名 `translateCommands` | **已补**；方法名以实现为准（`translateAndDraw` / `beginFrameFor` / `startDeviceFrame` / `endDeviceFrame`），成员补 `m_hasBatch` / `m_frameFailed` / `m_affinity` / `m_segmentCapacity` | 文档与代码同步 |
| D10 | §4A.1 `kAtlasPageSize` / `kMaxGlyphPixels` | **代码名 `kPageSize` / `kMaxGlyphExtent` 为准** | 实现即事实；§15 S4 的"统一命名"以代码为准 |
| D11 | §9 `CRISP_GPU_TESTS` 选项 | **实际为 `CRISP_RHI_D3D11` / `CRISP_RHI_OPENGL`（默认 ON，受 `if(WIN32)` 守卫）** | RHI2 前不存在 GPU 测试目标 |
| D12 | §4.7/§19 "trivially constructible" | **改为 "noexcept + 零分配"** | C++ trait 层不成立（NSDMI + 用户声明 ctor 即非 trivial）；真正的不变量是"ctor 不分配、不抛" |

**RHI1a 实际验收状态**（对应 §11）：几何级顶点断言 ✅、1000 矩形 1 draw ✅、
容量中途切批 ✅（注入段容量）、零分配 ✅（`operator new` 计数）、
失败注入 ✅（beginFrame / present / createTexture / uploadVertices）、
**Ref vs PixelBuffer 实心树逐像素一致 ✅**、trace 相位记录 ✅。
文本路径与 solid↔textured 端到端切批 → **RHI1b**。

---

## 21. 修订记录（rev.7 -> rev.8，RHI2/RHI3 实现回写）

RHI2（D3D11 离屏）与 RHI3（D3D11 真实窗口交换链）实现后的文档同步。核心决策
与代码审查发现一并回写。

| # | rev.7 说法 | rev.8 修正 | 原因 |
|---|-----------|-----------|------|
| E1 | §5.0 提及 flip model / `Present1` | **D3D11 后端改用 `DXGI_SWAP_EFFECT_DISCARD`（bitblt 模型）+ 经典 `IDXGISwapChain::Present`** | **Intel Iris Xe 驱动在 32 位进程下 `IDXGISwapChain1::Present1` 稳定崩溃**（dxgi.dll 内 `CompatString` 附近），dirty-rect 变体返回 `INVALID_CALL`、干净调用直接崩溃；经典 `Present` 正常。DISCARD 链任意 SyncInterval 合法、无需 ALLOW_TEARING、跨 Present 保留 backbuffer 内容（整目标拷贝契约仍保守成立）。§5.0 的表述改为"拷贝源 = 最近 beginFrame 目标、尺寸不匹配返回 `kTargetSizeInvalid`" |
| E2 | §4.6 blit 契约未定义尺寸不匹配 | **补：blit 前校验源与链尺寸，不匹配返回 `kTargetSizeInvalid`**（`kSwapChainFailure` 语义错误——链存在且可 present，是调用方目标尺寸错） | 审计 WARN-1 rev.1；审查 S2 测试增强锁定该分支 |
| E3 | §6 所有权未细化 attach 失败 | **`attachSurface` build-then-release：先建新链、成功才替换旧链并提交 hwnd；失败回滚 hwnd 到 previous** | 避免"已绑窗无链"僵尸态；MUST-2 rev.1 |
| E4 | §5.5 resize 尺寸来源未明确 | **窗口路径 `m_impl->size` 记录真实客户区（`GetClientRect`）而非调用方入参** | DPI 虚拟化下入参可能 ≠ 客户区；审计 WARN-1 rev.1（归档注释在 `resizeTarget` 内） |
| E5 | §4.6 `dirtyHint` 注释提 `Present1` | **改为"advisory（尽可能告知合成器），绝不限制拷贝"** | 经典 `Present` 无 dirty rect 通道 |
| E6 | §9A 未登记管线复用所有权 | **补：`createPipeline` 复用 create 期内建着色器并 `AddRef()`** | 审查 WARN-2 rev.1 |
| E7 | present 失败语义未分类 | **`DXGI_ERROR_DEVICE_REMOVED/RESET` 统一走 `kSwapChainFailure` 降级路径，且重置链避免重复失败** | 审计 WARN-1 rev.2；设备失效即重建，区分码无意义 |

**RHI2/RHI3 实际验收状态**：
- RHI2：D3D11 离屏 → `rhi_pixel_compare`：D3D11 vs Ref 逐像素一致 ✅（仅不透明实心）
- RHI3：真实窗口冒烟 ✅（`rhi_d3d11_window_swapchain_lifecycle`：attach → frame → blit → present#1 → resize（ResizeBuffers 保留同链）→ present#2 → detach；尺寸不匹配 → `kTargetSizeInvalid` ✅）；ctest 16/16 全绿
- 冒烟稳定性：**经典 `Present` + DISCARD 模型**下 Intel Iris Xe 上 5/5 稳定通过（`Present1` 曾 5/5 崩溃）
- 门禁：代码审计 CONDITIONAL→（修复 4 WARN）→ PASS 级；代码审查 CONDITIONAL（W1/W2 文档登记 + S2 测试增强已落地）

---

DEPLOYED_OK
