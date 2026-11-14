# RHI 渲染硬件接口（crisp::rhi）架构规范

> 权威依据：`docs/ui/03-rewrite-proposal.md` §2.3（平台层例外条款）、`docs/ui/05-ui2-architecture.md` §4.2（`CtPaintBackend` 契约）、`AGENTS.md` 六项设计原则。
> 前置：UI1-UI6 + O4 全部 DEPLOYED_OK。RHI 是 UI 子系统之后的**第四个后端层**：把 `CtPainter` 记录的命令流从 CPU 光栅化（PixelBuffer / GDI）升级到 GPU 渲染，**不改变控件层与 `CtPaintBackend` 的任何契约**。
> 本文件是 RHI0 的交付物（方案设计，不含实现代码）。实现按 RHI1-RHI4 里程碑推进。

---

## 1. 范围与目标

### 1.1 目标

| # | 目标 | 判据（可测） |
|---|------|-------------|
| G1 | **GPU 后端**：`CtPaintBackend` 的第三个实现，把记录命令翻译成 GPU 绘制 | 同一控件树在 RHI 后端与 PixelBuffer 后端**逐像素一致**（text 除外） |
| G2 | **设备抽象**：硬件 API 无关的 `CtRenderDevice`（D3D11 / OpenGL / 可选 D3D12·Vulkan） | NullDevice 后端可离屏测；两真机后端共用一份渲染逻辑 |
| G3 | **批合并**：`fillRect` 合批为三角带、`drawText` 走 glyph atlas，把 N 条命令压到 O(1) 次 draw call | draw call 计数断言（N=1000 实心矩形 → 1 次 draw） |
| G4 | **契约不变**：`CtPaintBackend` / `CtPainter` / 控件层零改动 | 既有 133 个 ui 用例不改一行仍全绿 |
| G5 | **热路径零堆分配**：命令 → 顶点数据的转换在预分配缓冲内完成 | 分配计数断言（一帧 N 条命令 → 0 次 malloc） |
| G6 | **失败可降级**：设备创建失败 / 特性缺失时降级到 PixelBuffer 而非崩溃 | 注入失败 → 返回 `CtResult` 错误，应用可回退 |

### 1.2 非目标（Non-Goals）

| 能力 | 依据 |
|------|------|
| 3D 几何 / 场景图 / 相机 | 本项目是 GUI 框架；RHI 只服务 2D 绘制命令 |
| 通用着色器语言 / 着色器编译器 | 不重写 glslang / DXC；首版用**内置固定着色器**（提交为 D3D11 bytecode 与 GLSL 源） |
| 计算着色器 / 存储纹理 | UI 绘制不需要（后续若做滤镜再单独立项） |
| 多 GPU / 显式多队列 / 手动同步 | 单队列隐式同步足够（对齐"简单正确优先"） |
| 窗口系统 / 交换链管理 | 复用 UI3 的 `CtPlatformWindow`；RHI 只接收 surface 句柄 |
| 硬件光栅化文本排版（富文本 / 换行） | 沿用 UI2：单行文本 + 后端度量 |

---

## 2. 经典案例对照（设计输入）

RHI 的分层不是凭空设计，直接对照两个成熟实现，只取适合本项目的部分。

### 2.1 Qt QRhi

| QRhi 设计 | 本项目采用 | 理由 |
|-----------|-----------|------|
| 抽象"资源 + 管线 + 命令缓冲"，后端用 `QRhi<Api>` 派生 | ✅ 采用 | 这是能同时覆盖 D3D11/GL 的最小分层 |
| `newTexture/newBuffer/newGraphicsPipeline` **返回指针，由调用方 `unique_ptr` 拥有** | ✅ 采用 | 对齐项目"所有权明确"（P5）；RHI 不隐藏资源生命周期 |
| `QRhiResourceUpdateBatch`（每帧一次，批量上传） | ✅ 采用 | 对齐 UI2 已有的"一帧一 flush"模型（D2 合批） |
| `QRhiCommandBuffer`（beginPass/endPass、setGraphicsPipeline、draw） | ✅ 采用（简化） | 保留 pass 概念，去掉 render pass 兼容性描述符 |
| 着色器统一写一种语言 → 编译为 SPIR-V → 打包 `.qsb` | ❌ 不采用 | 需要 Qt Shader Tools；本项目用**内置固定着色器**（2 个：solid quad、glyph） |
| `QRhiRenderPassDescriptor` / 管线兼容性校验 | ❌ 首版跳过 | 只有一条"绘制到离屏纹理 / 窗口"路径，兼容性是常量 |
| 明确声明"无源码/二进制兼容保证" | ⚠️ 部分采用 | 本项目内部自用，但仍把 RHI 放在**独立头文件边界**，允许后续演进 |
| 特性标志 `Feature` 运行期查询 | ✅ 采用（最小集） | 只需 `kCompute`/`kMsaa`/`kTextureReadback` 三项 |

### 2.2 Skia

| Skia 设计 | 本项目采用 | 理由 |
|-----------|-----------|------|
| `SkCanvas`（记录/立即绘制）→ `GrDirectContext` → `GrBackend*` 三层 | ✅ 采用同一形状 | 本项目对应：`CtPainter`（记录）→ `CtRhiBackend`（翻译）→ `CtRenderDevice`（提交） |
| 2D 绘制**批量合批**：同类状态合并、减少 state change | ✅ 核心采用 | 这是 G3 的主要来源 |
| **Glyph atlas**：字形光栅化一次进纹理，绘制变成纹理 quad | ✅ 核心采用 | 文本绘制从"逐字 CPU 光栅"变成"纹理采样" |
| 坐标用 float、矩阵统一变换 | ✅ 采用 | 现有 `CtPainter::translate` 是 int；翻译到 float 顶点 |
| 延迟绘制 `GrDeferredDisplayList`（DDL）支持跨线程录制 | ❌ 不采用 | 违背项目"线程规则显式"：绘制固定在 UI 线程 |
| 预乘 alpha 作为内部不变量 | ✅ 采用（关键） | UI2 当前**无混合**（只有实心填充）；引入 alpha 后必须定死预乘，否则边缘发黑 |
| `SkSurface` 抽象（离屏 / 窗口统一） | ✅ 采用 | `CtRenderTarget` 统一两者，便于逐像素对比测试 |

> **取舍总结**：取 QRhi 的**资源/管线/命令**分层与 Skia 的**合批 + glyph atlas + 预乘 alpha**；拒绝两者的权重部分（着色器工具链、DDL 跨线程、render pass 兼容性）。

---

## 3. 分层架构

```mermaid
graph TD
    A["控件层<br/>CtWidgetBase / CtLabel / ..."] --> B["CtPainter<br/>记录式命令缓冲（不变）"]
    B --> C["CtPaintBackend 抽象（不变）"]
    C --> D["PixelBuffer 后端<br/>CPU，测试基线"]
    C --> E["GDI 后端<br/>CPU，Win32 窗口"]
    C --> F["CtRhiPaintBackend<br/>新：命令 → 顶点批"]
    F --> G["CtRenderDevice<br/>新：硬件 API 抽象"]
    G --> H["NullDevice<br/>离屏无 GPU，可测"]
    G --> I["D3D11 设备"]
    G --> J["OpenGL 设备"]
    G -.-> K["D3D12 / Vulkan<br/>可选"]
```

### 3.1 层职责边界（强制）

| 层 | 职责 | 禁止 |
|----|------|------|
| 控件层 | 决定"画什么"（颜色/矩形/文本） | 不感知后端存在 |
| `CtPainter` | 状态机 + 记录 + 提交 | 不改（RHI 使其零改动） |
| `CtPaintBackend` 实现 | 消费 `CtPaintCmd` 批 | 不直接调用平台 API（除 GDI/Pixel 这类同层后端） |
| **`CtRhiPaintBackend`** | 命令 → 顶点/索引/绘制调用（合批、atlas） | **不调用任何 D3D/GL 符号** |
| **`CtRenderDevice`** | 资源创建、命令提交、present | 不认识 `CtPaintCmd`（只认识顶点/纹理/管线） |
| 平台设备后端 | D3D11 / GL 具体调用 | 不含 UI 语义（不知道"复选框"） |

**这条边界是本方案的核心约束**：`CtRhiPaintBackend` 可完全用 NullDevice 做单元测试，真机后端只需保证"同样的顶点/纹理输入产生同样的像素"。

---

## 4. 关键类型（New Types）

### 4.1 设备抽象

```cpp
namespace crisp::rhi {

/// Hardware graphics API behind a device.
enum class CtRhiApi : std::uint8_t { kNull, kD3D11, kOpenGL, kD3D12, kVulkan };

/// Optional capabilities (QRhi Feature 的最小集).
enum class CtRhiFeature : std::uint32_t {
    kNone = 0,
    kTextureReadback = 1u << 0, ///< readRenderTarget() works (pixel tests)
    kMsaa            = 1u << 1, ///< multisample render targets
};

/// Opaque surface handle: the device never owns the window (UI3 owns it).
struct CtRhiSurfaceHandle {
    void* native = nullptr; ///< HWND / GL context — backend-interpreted
};

/// Device creation outcome: no exceptions cross this boundary (R6 of the
/// event system's error model, reused here).
struct CtRhiDeviceDesc {
    CtRhiApi api = CtRhiApi::kNull;
    bool enableDebugLayer = false;
    int preferredSwapInterval = 1;
};

} // namespace crisp::rhi
```

`CtRenderDevice` 是**纯接口**（无状态），生命周期由调用方 `unique_ptr` 持有：

```cpp
class CtRenderDevice {
public:
    virtual ~CtRenderDevice() = default;

    /// The backend this device implements + its capability bits.
    virtual CtRhiApi api() const noexcept = 0;
    virtual bool supports(CtRhiFeature f) const noexcept = 0;

    /// Attach/detach a window surface; present() targets the attached one.
    virtual bool attachSurface(const CtRhiSurfaceHandle& h) noexcept = 0;
    virtual void detachSurface() noexcept = 0;

    /// Resource factories. Returned objects are owned by the CALLER
    /// (std::unique_ptr) — the device keeps no registry (QRhi model, and the
    /// project's "ownership is explicit" rule).
    virtual std::unique_ptr<CtRhiTexture> createTexture(
        const CtRhiTextureDesc& desc) noexcept = 0;
    virtual std::unique_ptr<CtRhiBuffer> createBuffer(
        const CtRhiBufferDesc& desc) noexcept = 0;
    virtual std::unique_ptr<CtRhiPipeline> createPipeline(
        const CtRhiPipelineDesc& desc) noexcept = 0;

    /// One frame: uploads -> draws -> present. Called ONCE per paint pass by
    /// CtRhiPaintBackend::flush(), on the UI thread only.
    virtual bool beginFrame(CtRhiResourceUpdateBatch& uploads) noexcept = 0;
    virtual void draw(const CtRhiDrawCmd* cmds, std::size_t count) noexcept = 0;
    virtual bool endFrame() noexcept = 0;

    /// Off-screen backends only: copy the color target into `out`.
    virtual bool readRenderTarget(CtRhiReadback& out) noexcept = 0;
};
```

### 4.2 资源描述（值语义、POD 为主）

```cpp
enum class CtRhiPixelFormat : std::uint8_t {
    kRgba8Unorm = 0,      ///< matches CtPixelFormat::kRgba8888
    kRgba8UnormSrgb = 1,  ///< future: sRGB-correct blending
    kR8Unorm = 2,         ///< glyph atlas coverage channel
};

struct CtRhiTextureDesc {
    int width = 0;
    int height = 0;
    CtRhiPixelFormat format = CtRhiPixelFormat::kRgba8Unorm;
    bool renderTarget = false;   ///< can be a color attachment
    bool mipmaps = false;
};

struct CtRhiBufferDesc {
    std::size_t sizeBytes = 0;
    bool dynamic = false; ///< re-uploaded every frame (vertex/uniform)
};

/// One draw call: a pipeline + a vertex range + a bindings set.
struct CtRhiDrawCmd {
    CtRhiPipeline* pipeline = nullptr;
    const CtRhiBuffer* vertexBuffer = nullptr;
    std::uint32_t firstVertex = 0;
    std::uint32_t vertexCount = 0;
    const CtRhiTexture* texture = nullptr; ///< nullptr = solid-color path
    CtRect scissor;                        ///< clip (device px)
};
```

### 4.3 顶点格式（固定，两个顶点流合一）

```cpp
/// The ONLY vertex format RHI knows: position + rgba + uv. Both the solid
/// and the glyph path use it, so one pipeline layout serves all draws.
struct CtRhiVertex {
    float x, y;         ///< device pixels
    float u, v;         ///< 0..1 texture coords (unused for solid)
    std::uint8_t r, g, b, a; ///< colors are ALREADY PREMULTIPLIED
};
static_assert(sizeof(CtRhiVertex) == 24, "vertex layout must stay packed");
```

### 4.4 Glyph atlas（文本的 GPU 路径）

```cpp
/// Fixed-capacity glyph atlas (Skia model, single-page for v1).
/// 512x512 R8 = 256 KB, uploaded ONCE and patched incrementally.
class CtGlyphAtlas {
public:
    static constexpr int kAtlasSize = 512;

    /// Reserve a cell for (font, codepoint); returns false when the atlas
    /// is full (v1: caller falls back to the CPU text path for that run).
    /// NOT on the hot path — a glyph is rasterized once per (font, cp).
    bool ensureGlyph(const CtFont& font, char16_t codepoint) noexcept;

    /// The cached cell (valid only when ensureGlyph returned true).
    struct Cell { float u0, v0, u1, v1; int width, height, bearingX, bearingY; };
    bool lookup(const CtFont& font, char16_t codepoint, Cell& out) const noexcept;
};
```

---

## 5. `CtRhiPaintBackend` 翻译规则

`CtPaintBackend` 契约不变（`size/submitCommands/flush/present/fontMetrics`），翻译发生在 `flush`：

| 记录命令 | 翻译结果 |
|----------|----------|
| `kFillRect`（不透明） | 1 个 quad = 2 三角 = 6 顶点，进 **solid 批** |
| `kFillRect`（alpha < 255） | 同上，但颜色预乘后进批（需开启混合） |
| `kDrawText` | 逐码点查 atlas → 每个字形 1 quad，进 **glyph 批**；atlas 未命中则 `ensureGlyph` + 标记"本帧需上传 atlas 区域" |
| `clip`（`CtRegion` damage） | 合批时作为 scissor 分组边界；scissor 变化 → 新 draw call |
| `translate` | 记录期已折算进 `CtPaintCmd` 坐标（UI2 D3），RHI 不再处理 |

**合批算法（O(N) 单遍）**：

```
flush():
  beginFrame(uploads)
  for cmd in cmds:
     if cmd 需要新 scissor 或 批容量满:
         flushCurrentBatch()          // -> draw()
         startNewBatch(scissor)
     appendVertices(cmd)              // 预分配缓冲，无 malloc
  flushCurrentBatch()
  endFrame()                          // 内部 present（窗口）或留待读回（离屏）
```

**合批不变量（测试断言）**：
- 同一 scissor 下连续的 `fillRect` 必须合并成 **1 次** draw call；
- 顶点数 = 6 × quad 数；
- scissor 变化必须切批（否则裁剪错误）；
- 顺序保持：绘制顺序 == 记录顺序（不重排，UI 依赖 z 序）。

---

## 6. 线程与所有权

| 规则 | 内容 |
|------|------|
| **设备归属** | `CtRenderDevice` 绑定创建它的线程；所有方法走 `assertSameThread`（复用事件系统 `CtThreadAffinity`），跨线程调用 debug abort / release 返回 false |
| **一帧一次** | `beginFrame/endFrame` 严格成对，由 `CtRhiPaintBackend::flush()` 调用；重入 = 契约违反（assert） |
| **资源所有权** | 设备工厂返回 `unique_ptr`，调用方持有；设备析构**不**回收已发出的资源（调用方必须先释放）—— 与 QRhi 一致，避免隐藏注册表 |
| **窗口所有权** | 窗口归 UI3 的 `CtPlatformWindow`；RHI 只持有 `native` 句柄副本，绝不 release |
| **atlas 所有权** | `CtGlyphAtlas` 归 `CtRhiPaintBackend`；纹理对象归设备，二者生命周期由后端统一管理（RAII） |

**明确不做跨线程录制**（Skia DDL 那套）：UI 绘制固定在 UI 线程，符合项目"线程规则显式"原则。

---

## 7. 零分配保证

| 路径 | 保证 | 手段 |
|------|------|------|
| `fillRect` → 顶点 | 0 次 malloc | 每帧预分配顶点缓冲（容量 `kMaxPaintCmds * 6`，约 8192×6×24B ≈ 1.15 MB，**构造时一次性**分配） |
| `drawText` → 顶点 | 0 次 malloc | 同上；atlas 查找是纯读 |
| 命令 → 批 | 0 次 malloc | 单遍遍历，无中间容器 |
| **首次出现新字形** | **允许** 1 次光栅化 + 1 次小区域上传 | 非热路径（每个 (font, cp) 一次） |
| 每帧提交 | 0 次 malloc | `CtRhiResourceUpdateBatch` 定容预分配 |

> 1.15 MB 顶点缓冲与 UI2 的 `kMaxPaintCmds=8192` 命令缓冲同数量级，符合既有内存纪律。

---

## 8. 测试计划

| 层 | 测试 | 判据 |
|----|------|------|
| **NullDevice** | 设备创建 / 特性查询 / 资源工厂 / 帧序列 | 无 GPU 也能测；断言 `beginFrame`→`draw`→`endFrame` 的调用计数与顺序 |
| **NullDevice** | 合批正确性 | 1000 个同 scissor `fillRect` → **1 次** draw；顶点数 = 6000 |
| **NullDevice** | 合批切分 | scissor 交替 → draw 次数 = scissor 段数；顺序与记录一致 |
| **NullDevice** | 零分配 | 一帧 N 条命令 → `g_allocCount == 0`（复用 `tests/ui/alloc_tracking.h`） |
| **NullDevice** | 设备/线程契约 | 异线程 `beginFrame` → 断言/降级；重入 → 断言 |
| **Glyph atlas** | 字形缓存 | 同一 (font, cp) 第二次 `ensureGlyph` 不重新光栅化（计数断言）；atlas 满 → 返回 false |
| **D3D11 离屏** | 逐像素一致 | 渲染到 R8/RGBA8 纹理 → 读回 → 与 `CtPaintBackendPixelBuffer` 输出**逐像素相同**（文本按字形可用范围放宽） |
| **D3D11 窗口** | 冒烟 | 真实窗口 `flush` 后 present 成功；`present` 失败 → 不写 kPainted（沿用 UI2 J2 契约） |
| **OpenGL 离屏** | 逐像素一致 | 同 D3D11 判据（跨后端一致性） |
| **降级** | 设备创建失败 | 注入失败 → `CtResult` 错误 → 应用可回退 PixelBuffer |

**CTest 目标**：`rhi_tests`（NullDevice + atlas，无 GPU 依赖）、`rhi_d3d11_tests`、`rhi_gl_tests`、`rhi_pixel_compare`（三后端对比，仿 O4 双跑）。

---

## 9. CMake 与模块结构

```
src/rhi/
├── ct_rhi_types.h             值类型（格式/描述/顶点/绘制命令）
├── ct_render_device.h         CtRenderDevice 纯接口
├── ct_glyph_atlas.h/.cpp      字形图集（核心层，零平台依赖）
├── ct_rhi_paint_backend.h/.cpp  CtPaintBackend -> 顶点批（核心层，零平台依赖）
├── null/ct_render_device_null.h/.cpp
├── d3d11/ct_render_device_d3d11.h/.cpp     (if(WIN32))
└── gl/ct_render_device_gl.h/.cpp           (if(Qt6_FOUND) 或 WIN32+GL)
```

```cmake
add_library(crisp_rhi STATIC
    ct_glyph_atlas.cpp
    ct_rhi_paint_backend.cpp
    null/ct_render_device_null.cpp)
target_link_libraries(crisp_rhi PUBLIC crisp::ui)

if(WIN32)
    target_sources(crisp_rhi PRIVATE d3d11/ct_render_device_d3d11.cpp)
    target_link_libraries(crisp_rhi PRIVATE d3d11 dxgi)
endif()
if(Qt6_FOUND OR WIN32)
    target_sources(crisp_rhi PRIVATE gl/ct_render_device_gl.cpp)
endif()
add_library(crisp::rhi ALIAS crisp_rhi)
```

**依赖纪律**：`crisp_rhi` 的核心部分（atlas + paint backend + Null）**零 Qt/零平台头**；只有 `d3d11/` 与 `gl/` 目录允许平台 API。这与 UI3 的"平台层例外条款"一致。

---

## 10. 决策日志（Decision Log RHI-D1–Dn）

| 编号 | 裁决 | 结论（权威） | 依据 |
|------|------|-------------|------|
| RHI-D1 | 是否引入第三方 RHI | **否**，自研 `CtRenderDevice` | 项目"零框架依赖"；Dawn/BGFX 体积与构建负担远超收益 |
| RHI-D2 | 着色器策略 | **内置固定着色器**（solid + glyph），不引入 glslang/DXC | 只有 2 个绘制路径；着色器编译工具链是纯负担 |
| RHI-D3 | 首版后端 | **Null + D3D11**（Win32 主平台），OpenGL 次之 | D3D11 覆盖目标平台；Null 保证无 GPU 可测 |
| RHI-D4 | 合批粒度 | **按 scissor 分段 + 满批切分**，不重排命令 | UI 依赖 z 序；重排会改变语义 |
| RHI-D5 | 文本路径 | **glyph atlas 纹理 quad**；atlas 满则该段回退 CPU 文本 | Skia model；单页 512² 足够首版 |
| RHI-D6 | alpha 模型 | **预乘 alpha 为内部不变量** | 非预乘会导致边缘发黑；必须在顶点生成时就预乘 |
| RHI-D7 | 顶点缓冲容量 | 预分配 `kMaxPaintCmds * 6` 顶点（≈1.15 MB），构造时一次 | 与 UI2 命令缓冲同纪律；零分配热路径 |
| RHI-D8 | 资源所有权 | 工厂返回 `unique_ptr`，设备无注册表 | QRhi + 项目 P5（所有权明确） |
| RHI-D9 | 错误模型 | **返回值 + `CtResult`-式错误**，异常不跨 RHI 边界 | 与事件系统/线程子系统一致 |
| RHI-D10 | 跨线程录制 | **明确不做**（无 DDL） | 违背"线程规则显式"；UI 绘制固定 UI 线程 |
| RHI-D11 | 与 `CtPaintBackend` 的关系 | **新增后端实现**，接口零改动 | G4；保证控件层与既有测试不受影响 |
| RHI-D12 | sRGB | 首版 `kRgba8Unorm`（无 sRGB 转换），保留 `kRgba8UnormSrgb` 枚举 | 逐像素对比测试要求与 PixelBuffer 完全一致；sRGB 会引入 gamma 差 |

---

## 11. 里程碑与验收

| 里程碑 | 内容 | 验收 |
|--------|------|------|
| **RHI0** | 本方案 + 架构审查 | 本文档 `READY_FOR_REVIEW` |
| **RHI1** | `ct_rhi_types.h` + `CtRenderDevice` 接口 + **NullDevice** + `CtGlyphAtlas` + `CtRhiPaintBackend`（翻译 + 合批） | `rhi_tests` 全绿：合批计数、顶点数、零分配、线程契约、atlas 缓存 |
| **RHI2** | D3D11 设备（离屏纹理 → 读回） | `rhi_pixel_compare`：D3D11 vs PixelBuffer **逐像素一致**（纯色矩形 100%） |
| **RHI3** | D3D11 窗口 present（复用 `CtPlatformWindowWin32` 的 HWND） | 真实窗口冒烟；present 失败不写 kPainted |
| **RHI4** | OpenGL 设备（Qt 宿主 / 跨平台） | 同 RHI2 判据（跨后端一致） |
| RHI5（可选） | D3D12 / Vulkan、MSAA、纹理滤镜效果 | — |

**每个里程碑走项目流程**：编码 → 代码审计子agent（分档）→ 修复 → 代码审查子agent → 修复 → 测试部署子agent → `DEPLOYED_OK`。

---

## 12. 风险与缓解

| 风险 | 影响 | 缓解 |
|------|------|------|
| 逐像素一致性难以达成（舍入差异） | RHI2/RHI4 验收卡住 | 只对比**实心矩形**（无抗锯齿）；文本对比放宽为"字形覆盖区域内一致"；所有坐标为整数像素 |
| glyph atlas 光栅化质量与 CPU 路径不一致 | 文本像素不一致 | 首版 atlas 由**同一** CPU 光栅器生成（复用 PixelBuffer 的字形逻辑），保证来源一致 |
| D3D11 顶点缓冲 1.15 MB 常驻 | 内存 | 与命令缓冲同数量级；若紧张可改为分帧分段上传 |
| 新旧后端并存导致行为漂移 | 回归风险 | G4：接口不变 + 既有 133 用例不改仍全绿，作为持续回归网 |
| 设备创建失败（无显卡 / 远程桌面） | 崩溃 | G6：**NullDevice 永远可用**；D3D11 失败回退 Null/Pixel |
| 软件渲染环境（CI） | 测试不可跑 | NullDevice 覆盖逻辑层；真机测试按 `if(WIN32)` 条件注册，CI 无 GPU 时 skip（显式记录 skip 原因） |

---

## 13. 开放问题（Open Questions）

| # | 问题 | 倾向方案 | 裁决点 |
|---|------|----------|--------|
| 1 | glyph atlas 用 R8 还是 RGBA8 | **R8**（覆盖率单通道，采样时乘以文字色） | RHI1 编码前 |
| 2 | atlas 用单页还是 LRU 多页 | 首版**单页**，满则回退 CPU 文本 | RHI1 |
| 3 | `CtRhiPaintBackend` 是否需要自己的 `sizeHint` 文本度量路径 | 复用现有 `fontMetrics` 能力（atlas 光栅器提供真实度量） | RHI1 |
| 4 | 是否支持 MSAA | 首版**否**（与 PixelBuffer 逐像素对齐）；RHI5 可选 | RHI2 |
| 5 | D3D11 用立即上下文还是延迟上下文 | **立即上下文**（单线程 UI 绘制） | RHI2 |
| 6 | 窗口 present 与 `CtBackingStore` 的职责边界 | `CtBackingStore` 不感知 RHI；RHI 后端自持 present | RHI3 |

---

## 14. 后续

- 本方案通过架构审查后进入 RHI1 编码。
- RHI 落地后，`docs/status.md` 增列"渲染（RHI）"子系统行。
- 与既有子系统关系：RHI 是 `crisp::ui` 的**后端扩展**，不新增顶层子系统语义；命名空间用 `crisp::rhi` 以示分层。

---

READY_FOR_REVIEW
