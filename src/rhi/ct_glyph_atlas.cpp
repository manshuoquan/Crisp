// ct_glyph_atlas.cpp - glyph atlas (crisp::rhi).
//
// RHI1b implements the real caching + staging. RHI1a only needs the type to
// exist so the paint backend compiles; every method is a safe no-op that
// reports "no glyph".
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include "ct_glyph_atlas.h"

#include <algorithm>

namespace crisp::rhi {

namespace {
struct SlotUnused {};
} // namespace

struct CtGlyphAtlas::Impl {
    int placeholder = 0;
};

CtGlyphAtlas::CtGlyphAtlas() : m_impl(new Impl()) {}
CtGlyphAtlas::~CtGlyphAtlas() { delete m_impl; }

bool CtGlyphAtlas::lookup(const CtFontKey&, char16_t, Cell&) const noexcept {
    return false; // RHI1b: no page yet.
}

bool CtGlyphAtlas::ensure(const CtFontKey&, char16_t, Cell&) noexcept {
    return false; // RHI1b: rasterize + allocate.
}

CtRhiError CtGlyphAtlas::initPages(CtRenderDevice&) noexcept {
    return CtRhiError::kOk;
}

CtRhiError CtGlyphAtlas::uploadPatches(CtRenderDevice&) noexcept {
    return CtRhiError::kOk;
}

CtRhiTexture* CtGlyphAtlas::pageTexture(std::uint8_t) const noexcept {
    return nullptr;
}

} // namespace crisp::rhi
