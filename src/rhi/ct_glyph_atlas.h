#pragma once

// ct_glyph_atlas.h - multi-page glyph cache (crisp::rhi).
//
// R8 coverage pages with a 1 px gutter per cell (docs/ui/11-rhi-architecture.md
// section 4A.1 / section 9A). Platform-free: rasterization goes through the
// CtGlyphRasterizer interface.
//
// DEFERRED UPLOAD (section 5.2): a glyph inserted during frame N cannot be
// sampled by frame N (the texture upload happens before drawing), so it is
// staged and uploaded at the start of frame N+1.
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include <cstddef>
#include <cstdint>

#include "ct_glyph_rasterizer.h"

namespace crisp::rhi {

class CtRenderDevice;

/// Multi-page glyph cache. Not thread-safe; owned by the paint backend and
/// used only on the UI thread.
class CtGlyphAtlas {
public:
    static constexpr int kPageSize = 512;
    static constexpr int kMaxPages = 2;
    static constexpr int kCellGutterPx = 1;
    /// Max patches staged per frame (one per insertion batch).
    static constexpr int kMaxPatchesPerFrame = 8;
    /// Upper bound for one glyph's coverage (used to size the staging block).
    static constexpr int kMaxGlyphExtent = 64;

    /// One cached glyph.
    struct Cell {
        std::uint8_t page = 0;
        float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
        int width = 0, height = 0;
        int bearingX = 0, bearingY = 0;
        int advance = 0;
    };

    /// One pending upload: where plus the staged coverage pixels.
    struct Patch {
        std::uint8_t page = 0;
        int x = 0, y = 0, width = 0, height = 0;
        const std::uint8_t* pixels = nullptr; ///< staged R8 coverage
        std::size_t bytesPerRow = 0;
    };

    CtGlyphAtlas();
    ~CtGlyphAtlas();

    CtGlyphAtlas(const CtGlyphAtlas&) = delete;
    CtGlyphAtlas& operator=(const CtGlyphAtlas&) = delete;

    /// Look up only (pure read, zero allocation).
    bool lookup(const CtFontKey& font, char16_t cp, Cell& out) const noexcept;

    /// Look up, or rasterize + allocate a cell. False when the glyph is
    /// unsupported or all pages are full (the caller skips and counts it).
    /// Any exception from the rasterizer is caught HERE (section 4.5).
    bool ensure(const CtFontKey& font, char16_t cp, Cell& out) noexcept;

    /// Create the page textures through `device` (init phase).
    CtRhiError initPages(CtRenderDevice& device) noexcept;

    /// Upload the staged patches. On success the list is cleared; on failure
    /// it is kept so the next frame retries.
    CtRhiError uploadPatches(CtRenderDevice& device) noexcept;

    const Patch* patches() const noexcept { return m_patches; }
    int patchCount() const noexcept { return m_patchCount; }
    void clearPatches() noexcept { m_patchCount = 0; }

    /// Page texture for pipeline bindings (nullptr until initPages()).
    CtRhiTexture* pageTexture(std::uint8_t page) const noexcept;

    /// True when all pages are full.
    bool full() const noexcept { return m_full; }

private:
    // NOTE (audit M1): RHI1a deliberately has NO heap state. An earlier
    // revision allocated its Impl in the constructor, which runs inside
    // CtRhiPaintBackend's noexcept ctor - an OOM there would have terminated
    // the process, defeating the documented two-phase construction
    // (architecture doc section 4.7 / N9). RHI1b adds the page storage and
    // allocates it in initPages(), which returns CtRhiError.
    Patch m_patches[kMaxPatchesPerFrame]{};
    int m_patchCount = 0;
    bool m_full = false;
};

} // namespace crisp::rhi
