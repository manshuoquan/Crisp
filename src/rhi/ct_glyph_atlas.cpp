// ct_glyph_atlas.cpp - multi-page glyph cache implementation (crisp::rhi).
//
// Design: docs/ui/11-rhi-architecture.md section 4A.1.
//   - fixed open-addressing cache (no allocation on lookup or insert);
//   - 1 px gutter per cell so NEAREST/LINEAR sampling cannot bleed between
//     neighbouring glyphs;
//   - shelf allocation per page (simple, deterministic, no fragmentation
//     bookkeeping);
//   - a glyph rasterized in frame N is STAGED and uploaded at the start of
//     frame N+1 (deferred upload, section 5.2) - so the first frame that uses
//     a new glyph draws nothing for it and counts it as skipped.
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include "ct_glyph_atlas.h"

#include <new>
#include <utility>

#include "ct_render_device.h"

namespace crisp::rhi {

CtGlyphAtlas::CtGlyphAtlas() noexcept = default;
CtGlyphAtlas::~CtGlyphAtlas() = default;

std::uint32_t CtGlyphAtlas::hashKey(const CtFontKey& font,
                                    char16_t cp) noexcept {
    // FNV-1a over pixelSize + family + codepoint.
    std::uint32_t h = 2166136261u;
    const auto mix = [&h](std::uint32_t v) {
        h ^= v;
        h *= 16777619u;
    };
    mix(font.pixelSize);
    // Hash the WHOLE family, not just the stored prefix: two names that
    // share the first kMaxFamilyChars characters are distinct fonts and
    // must never share a cache slot.
    for (std::size_t i = 0; i < font.family.size(); ++i)
        mix(static_cast<std::uint32_t>(font.family[i]));
    mix(static_cast<std::uint32_t>(cp));
    return h;
}

CtGlyphAtlas::Slot* CtGlyphAtlas::findSlot(const CtFontKey& font,
                                           char16_t cp) noexcept {
    const std::uint32_t h = hashKey(font, cp);
    const std::size_t n = font.family.size() < kMaxFamilyChars
                              ? font.family.size()
                              : kMaxFamilyChars;
    std::size_t start = h & (kSlotCount - 1);
    for (std::size_t probe = 0; probe < kSlotCount; ++probe) {
        Slot& s = m_slots[(start + probe) & (kSlotCount - 1)];
        if (!s.used)
            return &s; // empty: the insert position
        // The FULL length participates: two families sharing the first
        // 32 chars would otherwise collide and hand back another
        // font's glyph.
        if (s.hash == h && s.pixelSize == font.pixelSize &&
            s.codepoint == cp &&
            s.familyLen == static_cast<std::uint32_t>(n) &&
            s.familyFullLen ==
                static_cast<std::uint32_t>(font.family.size())) {
            bool same = true;
            for (std::size_t i = 0; i < n; ++i) {
                if (s.family[i] != font.family[i]) {
                    same = false;
                    break;
                }
            }
            if (same)
                return &s;
        }
    }
    return nullptr; // table full
}

const CtGlyphAtlas::Slot* CtGlyphAtlas::findSlot(const CtFontKey& font,
                                                 char16_t cp) const noexcept {
    const std::uint32_t h = hashKey(font, cp);
    const std::size_t n = font.family.size() < kMaxFamilyChars
                              ? font.family.size()
                              : kMaxFamilyChars;
    const std::size_t start = h & (kSlotCount - 1);
    for (std::size_t probe = 0; probe < kSlotCount; ++probe) {
        const Slot& s = m_slots[(start + probe) & (kSlotCount - 1)];
        if (!s.used)
            return nullptr;
        // The FULL length participates: two families sharing the first
        // 32 chars would otherwise collide and hand back another
        // font's glyph.
        if (s.hash == h && s.pixelSize == font.pixelSize &&
            s.codepoint == cp &&
            s.familyLen == static_cast<std::uint32_t>(n) &&
            s.familyFullLen ==
                static_cast<std::uint32_t>(font.family.size())) {
            bool same = true;
            for (std::size_t i = 0; i < n; ++i) {
                if (s.family[i] != font.family[i]) {
                    same = false;
                    break;
                }
            }
            if (same)
                return &s;
        }
    }
    return nullptr;
}

bool CtGlyphAtlas::lookup(const CtFontKey& font, char16_t cp,
                          Cell& out) const noexcept {
    const Slot* s = findSlot(font, cp);
    if (!s || !s->used)
        return false;
    out = s->cell;
    return true;
}

bool CtGlyphAtlas::allocateCell(int w, int h, Cell& out) noexcept {
    const int cellW = w + kCellGutterPx;
    const int cellH = h + kCellGutterPx;
    if (cellW > kPageSize || cellH > kPageSize)
        return false; // cannot fit on any page

    for (int p = 0; p < kMaxPages; ++p) {
        if (!m_pageTextures[p])
            continue; // page not created yet
        PageState& st = m_pages[p];
        if (st.cursorX + cellW > kPageSize) {
            // Next shelf.
            st.cursorX = 0;
            st.cursorY += st.rowHeight;
            st.rowHeight = 0;
        }
        if (st.cursorY + cellH > kPageSize)
            continue; // this page is exhausted
        out.page = static_cast<std::uint8_t>(p);
        out.width = w;
        out.height = h;
        // The ink occupies [cursorX, cursorX + w) - the gutter is the slack
        // on the right/bottom edge, so sampling never crosses into the
        // neighbouring cell.
        out.u0 = static_cast<float>(st.cursorX) / static_cast<float>(kPageSize);
        out.v0 = static_cast<float>(st.cursorY) / static_cast<float>(kPageSize);
        out.u1 = static_cast<float>(st.cursorX + w) /
                 static_cast<float>(kPageSize);
        out.v1 = static_cast<float>(st.cursorY + h) /
                 static_cast<float>(kPageSize);
        st.cursorX += cellW;
        if (cellH > st.rowHeight)
            st.rowHeight = cellH;
        return true;
    }
    // Exhausted: latch, but only here - the earlier `cellW > kPageSize`
    // early return is a per-glyph rejection, not atlas exhaustion, and must
    // not turn text off for the rest of the session.
    m_full = true;
    return false;
}

bool CtGlyphAtlas::stagePatch(std::uint8_t page, int x, int y, int w, int h,
                              const CtGlyphBitmap& bmp) noexcept {
    if (!m_staging || m_patchCount >= kMaxPatchesPerFrame)
        return false;
    if (w <= 0 || h <= 0 || w > kMaxGlyphExtent || h > kMaxGlyphExtent)
        return false;

    // Each patch gets its own slot in the pre-allocated staging block.
    std::uint8_t* dst =
        m_staging.get() + static_cast<std::size_t>(m_patchCount) *
                              kPatchStagingBytes;
    const auto* src = bmp.coverage;
    if (!src)
        return false;
    for (int row = 0; row < h; ++row) {
        for (int col = 0; col < w; ++col)
            dst[static_cast<std::size_t>(row) * kMaxGlyphExtent +
                static_cast<std::size_t>(col)] =
                src[static_cast<std::size_t>(row) *
                        static_cast<std::size_t>(bmp.width) +
                    static_cast<std::size_t>(col)];
    }

    Patch& p = m_patches[m_patchCount];
    p.page = page;
    p.x = x;
    p.y = y;
    p.width = w;
    p.height = h;
    p.pixels = dst;
    p.bytesPerRow = kMaxGlyphExtent; // staged rows are padded to the max
    ++m_patchCount;
    return true;
}

bool CtGlyphAtlas::ensure(const CtFontKey& font, char16_t cp,
                          Cell& out) noexcept {
    // Fast path: already cached AND already uploaded (patch list empty for it
    // or it was uploaded in an earlier frame).
    Slot* existing = findSlot(font, cp);
    if (existing && existing->used) {
        out = existing->cell;
        return true;
    }
    if (!existing || m_slotUsed >= kSlotCount)
        return false; // cache full or pages full: caller counts the skip

    // Rasterize through the injected interface. It may throw (platform code),
    // and this function is noexcept, so the exception stops here (section 4.5).
    CtGlyphBitmap bmp;
    bool rasterized = false;
    try {
        rasterized = m_rasterizer && m_rasterizer->rasterize(font, cp, bmp);
    } catch (...) {
        rasterized = false;
    }
    if (!rasterized || !bmp.coverage || bmp.width <= 0 || bmp.height <= 0)
        return false;

    // Reject glyphs the staging block cannot hold BEFORE consuming any
    // shelf space: allocating first and failing to stage would leak one cell
    // per retry until the pages were exhausted and text stopped forever.
    // Report the advance even though nothing is drawn this frame: the caller
    // keeps the pen position correct while it skips the quad.
    out.advance = bmp.advance > 0 ? bmp.advance : bmp.width;
    out.width = bmp.width;
    out.height = bmp.height;
    out.bearingX = bmp.bearingX;
    out.bearingY = bmp.bearingY;

    if (bmp.width > kMaxGlyphExtent || bmp.height > kMaxGlyphExtent)
        return false;
    if (m_patchCount >= kMaxPatchesPerFrame)
        return false; // this frame's staging list is full: retry next frame

    Cell cell;
    if (!allocateCell(bmp.width, bmp.height, cell))
        return false; // pages exhausted -> skip + count

    // Stage for the NEXT frame: this frame cannot sample the new texels yet.
    // Staging cannot fail here (the bounds and slot count were checked above),
    // but roll the shelf back defensively if it ever does.
    const PageState saved = m_pages[cell.page];
    if (!stagePatch(cell.page, static_cast<int>(cell.u0 * kPageSize),
                    static_cast<int>(cell.v0 * kPageSize), bmp.width,
                    bmp.height, bmp)) {
        m_pages[cell.page] = saved; // undo the reservation: no cell leaked
        return false;
    }

    cell.bearingX = bmp.bearingX;
    cell.bearingY = bmp.bearingY;
    cell.advance = bmp.advance > 0 ? bmp.advance : bmp.width;

    // Insert into the cache (the slot found above is still empty).
    Slot* slot = findSlot(font, cp);
    if (!slot)
        return false;
    slot->used = true;
    slot->hash = hashKey(font, cp);
    slot->pixelSize = font.pixelSize;
    const std::size_t n = font.family.size() < kMaxFamilyChars
                              ? font.family.size()
                              : kMaxFamilyChars;
    slot->familyLen = static_cast<std::uint16_t>(n);
    slot->familyFullLen = static_cast<std::uint32_t>(font.family.size());
    for (std::size_t i = 0; i < n; ++i)
        slot->family[i] = font.family[i];
    slot->codepoint = cp;
    slot->cell = cell;
    ++m_slotUsed;

    // NOT usable this frame (deferred upload): the caller skips the quad but
    // still has the advance in `out`.
    out = cell;
    return false;
}

CtRhiError CtGlyphAtlas::initPages(CtRenderDevice& device,
                                  CtGlyphRasterizer& rasterizer) noexcept {
    if (ready())
        return CtRhiError::kOk;
    m_rasterizer = &rasterizer;

    // The ONLY allocation points: page textures + the staging block.
    try {
        m_staging.reset(new std::uint8_t[static_cast<std::size_t>(
            kMaxPatchesPerFrame) *
            kPatchStagingBytes]);
    } catch (...) {
        return CtRhiError::kOutOfDeviceMemory;
    }

    for (int p = 0; p < kMaxPages; ++p) {
        CtRhiTextureDesc d;
        d.width = kPageSize;
        d.height = kPageSize;
        d.format = CtRhiPixelFormat::kR8Unorm;
        d.renderTarget = false;
        CtRhiError err = CtRhiError::kOk;
        m_pageTextures[p] = device.createTexture(d, err);
        if (!m_pageTextures[p]) {
            // Roll back EVERY page created so far: leaving page 0 behind
            // would make ready() true while staging is gone, so the atlas
            // would look usable and silently draw nothing.
            for (int q = 0; q < p; ++q)
                m_pageTextures[q].reset();
            m_staging.reset();
            return err == CtRhiError::kOk ? CtRhiError::kOutOfDeviceMemory
                                          : err;
        }
    }
    return CtRhiError::kOk;
}

CtRhiError CtGlyphAtlas::uploadPatches(CtRenderDevice& device) noexcept {
    if (m_patchCount == 0)
        return CtRhiError::kOk;

    for (int i = 0; i < m_patchCount; ++i) {
        const Patch& p = m_patches[i];
        if (!m_pageTextures[p.page])
            continue;
        const CtRhiRect region{p.x, p.y, p.width, p.height};
        const CtRhiError err = device.uploadTexture(
            *m_pageTextures[p.page], region, p.pixels, p.bytesPerRow);
        if (err != CtRhiError::kOk)
            return err; // keep the list so the next frame retries
    }
    m_patchCount = 0; // success: the staged pixels are now in the page
    return CtRhiError::kOk;
}

CtRhiTexture* CtGlyphAtlas::pageTexture(std::uint8_t page) const noexcept {
    return page < kMaxPages ? m_pageTextures[page].get() : nullptr;
}

} // namespace crisp::rhi
