#pragma once

// ct_glyph_rasterizer.h - the pure glyph-rasterization interface
// (crisp::rhi).
//
// WHY AN INTERFACE: the glyph atlas must stay platform-free (it lives in
// the core library), but producing R8 coverage inherently needs a platform
// font API. The atlas depends on this interface; platform implementations
// (GDI / FreeType) live in the platform layer and tests inject a
// deterministic stub.
//
// EXCEPTION BOUNDARY (architecture doc section 4.5): the methods are NOT
// noexcept because a platform rasterizer may fail internally. Every call
// site inside the RHI (atlas ensure / paint-backend flush) sits in a
// noexcept function, so it MUST catch and convert to a skip - an exception
// escaping would call std::terminate.
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

#include "ct_render_device.h" // CtFontKey / CtRhiTextMetrics

namespace crisp::rhi {

/// R8 coverage for one glyph. `coverage` stays owned by the rasterizer and
/// is valid until the next rasterize() call on the same object.
struct CtGlyphBitmap {
    const std::uint8_t* coverage = nullptr;
    int width = 0;
    int height = 0;
    int bearingX = 0; ///< left offset from the pen position
    int bearingY = 0; ///< top offset from the baseline
    int advance = 0;  ///< horizontal advance (px)
};

/// Font rasterization contract (platform-implemented).
class CtGlyphRasterizer {
public:
    virtual ~CtGlyphRasterizer() = default;

    /// Rasterize (font, codepoint) into R8 coverage. False = unsupported
    /// (the caller skips the glyph and counts it).
    virtual bool rasterize(const CtFontKey& font, char16_t codepoint,
                           CtGlyphBitmap& out) = 0;

    /// Real text metrics; also backs CtPaintBackend::fontMetrics().
    virtual bool metrics(const CtFontKey& font, std::u16string_view text,
                         CtRhiTextMetrics& out) = 0;
};

} // namespace crisp::rhi
