#pragma once

// ct_glyph_atlas.h - multi-page glyph cache (crisp::rhi).
//
// R8 coverage pages with a 1 px gutter per cell (docs/ui/11-rhi-architecture.md
// section 4A.1 / section 9A). Platform-free: rasterization goes through the
// CtGlyphRasterizer interface.
//
// DEFERRED UPLOAD (section 5.2): a glyph inserted during frame N cannot be
// sampled by frame N (the texture upload happens before drawing), so it is
// staged, uploaded at the start of frame N+1, and drawn from then on.
//
// ZERO-ALLOCATION LOOKUP: the cache is a fixed-size open-addressing table keyed
// on (pixelSize, family, codepoint). The family is copied into a fixed 32
// char16_t field, so neither a hit nor a miss allocates - C++17 has no
// heterogeneous lookup for unordered_ containers, so a std::string key would
// have forced one allocation per glyph lookup.
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include <cstddef>
#include <cstdint>
#include <memory>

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
    /// Upper bound for one glyph's coverage (sizes the staging block).
    static constexpr int kMaxGlyphExtent = 64;
    /// Cache-table size (power of two; ~1000 distinct glyphs is plenty).
    static constexpr std::size_t kSlotCount = 1024;
    /// Longest font family the cache distinguishes (longer names hash only).
    static constexpr std::size_t kMaxFamilyChars = 32;
    /// Staged coverage per patch (worst case).
    static constexpr std::size_t kPatchStagingBytes =
        static_cast<std::size_t>(kMaxGlyphExtent) * kMaxGlyphExtent;

    /// One cached glyph. UVs are normalized page coordinates; the ink extends
    /// from (bearingX, -bearingY) relative to the pen position.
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

    CtGlyphAtlas() noexcept;
    ~CtGlyphAtlas();

    CtGlyphAtlas(const CtGlyphAtlas&) = delete;
    CtGlyphAtlas& operator=(const CtGlyphAtlas&) = delete;

    /// Look up only (pure read, zero allocation).
    bool lookup(const CtFontKey& font, char16_t cp, Cell& out) const noexcept;

    /// Look up, or rasterize + allocate a cell.
    ///
    /// Returns true only when `out` is usable THIS frame (a cache hit). A miss
    /// rasterizes the glyph and stages it for the NEXT frame, returning false
    /// (deferred upload, section 5.2).
    /// Any exception from the rasterizer is caught HERE (section 4.5).
    bool ensure(const CtFontKey& font, char16_t cp, Cell& out) noexcept;

    /// Create the page textures + the staging block and bind the rasterizer
    /// (init phase). This is the ONLY place the atlas allocates, and it
    /// reports failure instead of throwing (the backend ctor must stay
    /// noexcept and allocation-free). `rasterizer` is NOT owned.
    CtRhiError initPages(CtRenderDevice& device,
                         CtGlyphRasterizer& rasterizer) noexcept;

    /// Upload the staged patches. On success the list is cleared; on failure
    /// it is kept so the next frame retries (section 4A.1).
    CtRhiError uploadPatches(CtRenderDevice& device) noexcept;

    const Patch* patches() const noexcept { return m_patches; }
    int patchCount() const noexcept { return m_patchCount; }
    void clearPatches() noexcept { m_patchCount = 0; }

    /// Page texture for pipeline bindings (nullptr until initPages()).
    CtRhiTexture* pageTexture(std::uint8_t page) const noexcept;

    /// True when the pages are exhausted. Latched on purpose (there is no
    /// eviction in v1), but only set when a cell that COULD fit did not
    /// - an oversized glyph does not poison the atlas for the rest of
    /// the session.
    bool full() const noexcept { return m_full; }

    /// TEST HOOK: whether the pages are exhausted (see allocateCell).
    bool isFullForTest() const noexcept { return m_full; }

    /// True once initPages() succeeded.
    bool ready() const noexcept {
        // Both are required: page 0 alone would report ready while
        // staging is gone, and every glyph would silently vanish.
        return m_pageTextures[0] != nullptr && m_staging != nullptr;
    }

private:
    /// One cache entry. The family lives inline: 32 char16_t keeps the table
    /// allocation-free.
    struct Slot {
        std::uint32_t hash = 0;
        std::uint32_t pixelSize = 0;
        std::uint16_t familyLen = 0;   ///< chars copied (<= 32)
        std::uint32_t familyFullLen = 0; ///< TRUE length (collision-free)
        bool used = false;
        char16_t family[kMaxFamilyChars]{};
        char16_t codepoint = 0;
        Cell cell;
    };

    /// Per-page shelf allocator state.
    struct PageState {
        int cursorX = 0;
        int cursorY = 0;
        int rowHeight = 0;
    };

    /// Hash of (pixelSize, family, codepoint).
    static std::uint32_t hashKey(const CtFontKey& font, char16_t cp) noexcept;

    /// Find the slot for the key, or the empty slot where it would go (linear
    /// probing). Returns nullptr only when the table is full.
    Slot* findSlot(const CtFontKey& font, char16_t cp) noexcept;
    const Slot* findSlot(const CtFontKey& font, char16_t cp) const noexcept;

    /// Reserve a (w + gutter) x (h + gutter) cell. False when all pages full.
    bool allocateCell(int w, int h, Cell& out) noexcept;

    /// Copy coverage into the staging block and record a patch.
    bool stagePatch(std::uint8_t page, int x, int y, int w, int h,
                    const CtGlyphBitmap& bmp) noexcept;

    CtGlyphRasterizer* m_rasterizer = nullptr; ///< NOT owned (initPages)
    Slot m_slots[kSlotCount]{};
    PageState m_pages[kMaxPages]{};
    /// Page textures (created in initPages).
    std::unique_ptr<CtRhiTexture> m_pageTextures[kMaxPages];
    /// Staged coverage for the pending patches (allocated in initPages).
    std::unique_ptr<std::uint8_t[]> m_staging;
    Patch m_patches[kMaxPatchesPerFrame]{};
    int m_patchCount = 0;
    std::size_t m_slotUsed = 0;
    bool m_full = false;
};

} // namespace crisp::rhi
