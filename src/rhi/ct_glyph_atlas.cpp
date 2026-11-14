// ct_glyph_atlas.cpp - glyph atlas (crisp::rhi).
//
// RHI1b implements the real page storage, rasterization and staging. RHI1a
// only needs the type to exist so the paint backend compiles; every method is
// a safe no-op reporting "no glyph".
//
// IMPORTANT (audit M1): this type must be TRIVIALLY CONSTRUCTIBLE - it is a
// value member of CtRhiPaintBackend, whose constructor is noexcept and must
// not allocate (an OOM there would terminate). RHI1b therefore allocates page
// storage inside initPages(), which returns CtRhiError.
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include "ct_glyph_atlas.h"

namespace crisp::rhi {

CtGlyphAtlas::CtGlyphAtlas() = default;
CtGlyphAtlas::~CtGlyphAtlas() = default;

bool CtGlyphAtlas::lookup(const CtFontKey&, char16_t, Cell&) const noexcept {
    return false; // RHI1b: no page yet.
}

bool CtGlyphAtlas::ensure(const CtFontKey&, char16_t, Cell&) noexcept {
    return false; // RHI1b: rasterize + allocate.
}

CtRhiError CtGlyphAtlas::initPages(CtRenderDevice&) noexcept {
    return CtRhiError::kOk; // RHI1b: create the page textures here.
}

CtRhiError CtGlyphAtlas::uploadPatches(CtRenderDevice&) noexcept {
    return CtRhiError::kOk; // RHI1b: upload the staged coverage.
}

CtRhiTexture* CtGlyphAtlas::pageTexture(std::uint8_t) const noexcept {
    return nullptr;
}

} // namespace crisp::rhi
