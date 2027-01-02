// ct_paint_backend_gdi.cpp - UI3 GDI paint backend (platform layer).
// OPTIONAL deliverable (UI3 sec. 1.1 item 7 / WARN-5): renders the CtPainter
// command batch (CtPaintCmd) onto a window's DC via a memory DC, then
// BitBlt's the dirty rect on present(). CtBackingStore consumes it.
//
// The command set is UI2's: kFillRect (solid color) is executed via
// FillRect with a GDI brush; text (kDrawText) via DrawTextW with the
// resolved font; kBlit stays unsupported in UI3 (no image source yet).
// Thread-affined to the UI thread (CtThreadAffinity guard on entry).
//
// Authoritative spec: docs/ui/06-ui3-architecture.md sec. 1.1 item 7, sec. 9.1.

#include "ct_paint_backend_gdi.h"

#include <algorithm>
#include <cassert>
#include <climits>

#include "../ct_paint_cmd.h"   // CtPaintCmd / CtPaintCmdType
#include "../ct_paint_raster.h" // detail::CtPaintRaster
#include "../../event/ct_thread_affinity.h"  // CtThreadAffinity

namespace {

using crisp::ui::CtPaintCmd;
using crisp::ui::CtPaintCmdType;
using crisp::ui::CtRect;

/// Layout extent used when no explicit clip narrows the text box.
constexpr std::int64_t kTextLayoutExtent = 1024;

/// Clamp a 64-bit edge into the Win32 LONG coordinate range.
int satInt(std::int64_t v) noexcept {
    if (v > INT_MAX)
        return INT_MAX;
    if (v < INT_MIN)
        return INT_MIN;
    return static_cast<int>(v);
}

/// Convert a CtRect to a RECT without int edge overflow.
RECT gdiRect(const CtRect& r) noexcept {
    return RECT{satInt(r.x), satInt(r.y),
                satInt(static_cast<std::int64_t>(r.x) + r.width),
                satInt(static_cast<std::int64_t>(r.y) + r.height)};
}

/// Build a GDI font from a UTF-16 family view without assuming the view is
/// NUL-terminated (std::u16string_view is not).
HFONT createGdiFont(std::uint32_t pixelSize,
                    const std::u16string_view& family) noexcept {
    LOGFONTW lf{};
    const std::uint32_t capped =
        pixelSize > static_cast<std::uint32_t>(INT_MAX)
            ? static_cast<std::uint32_t>(INT_MAX)
            : pixelSize;
    lf.lfHeight = -static_cast<int>(capped);
    lf.lfWeight = FW_NORMAL;
    lf.lfCharSet = DEFAULT_CHARSET;
    lf.lfQuality = CLEARTYPE_QUALITY;
    const std::u16string_view name =
        family.empty() ? std::u16string_view(u"Segoe UI") : family;
    const std::size_t n =
        name.size() < LF_FACESIZE - 1u ? name.size() : LF_FACESIZE - 1u;
    for (std::size_t i = 0; i < n; ++i)
        lf.lfFaceName[i] = static_cast<wchar_t>(name[i]);
    lf.lfFaceName[n] = L'\0';
    return CreateFontIndirectW(&lf);
}

/// Draw one kDrawText command via DrawTextW (UI2 D7 single-line).
/// DT_NOCLIP is omitted so the DC clip region (set by executeGdiCommand)
/// bounds the glyphs; the layout rect is clamped to the effective clip.
void drawTextGdi(HDC dc, const CtPaintCmd& cmd, const CtRect& surface,
                 const CtRect& clip, bool hasClip) noexcept {
    if (cmd.text.size() > static_cast<std::size_t>(INT_MAX))
        return;
    std::int64_t r = static_cast<std::int64_t>(surface.x) + surface.width;
    std::int64_t b = static_cast<std::int64_t>(surface.y) + surface.height;
    if (hasClip) {
        r = std::min(r, static_cast<std::int64_t>(clip.x) + clip.width);
        b = std::min(b, static_cast<std::int64_t>(clip.y) + clip.height);
    }
    const std::int64_t l = std::max<std::int64_t>(cmd.origin.x, surface.x);
    const std::int64_t t = std::max<std::int64_t>(cmd.origin.y, surface.y);
    r = std::min(r, static_cast<std::int64_t>(cmd.origin.x) +
                        kTextLayoutExtent);
    b = std::min(b, static_cast<std::int64_t>(cmd.origin.y) +
                        kTextLayoutExtent);
    if (l >= r || t >= b)
        return;
    HFONT hf = createGdiFont(cmd.fontPixelSize, cmd.family);
    if (!hf)
        return;
    HGDIOBJ old = SelectObject(dc, hf);
    SetTextColor(dc, RGB(cmd.color.r, cmd.color.g, cmd.color.b));
    SetBkMode(dc, TRANSPARENT);
    RECT rc{satInt(l), satInt(t), satInt(r), satInt(b)};
    DrawTextW(dc, reinterpret_cast<LPCWSTR>(cmd.text.data()),
              static_cast<int>(cmd.text.size()), &rc,
              DT_LEFT | DT_TOP | DT_SINGLELINE | DT_NOPREFIX);
    SelectObject(dc, old);
    DeleteObject(hf);
}

/// Explicit per-command GDI dispatch (UI8 W1-a: no else fallback).
void executeGdiCommand(HDC dc, const CtPaintCmd& cmd,
                       const CtRect& surface) noexcept {
    const CtRect clip = crisp::ui::detail::CtPaintRaster::effectiveClip(
        cmd.clip, surface, cmd.hasClip);
    if (cmd.hasClip && clip.isEmpty())
        return; // explicit empty clip: draw nothing
    const bool hasClip = cmd.hasClip;
    int savedDc = 0;
    if (hasClip) {
        savedDc = SaveDC(dc);
        if (savedDc == 0)
            return; // cannot save DC state: skip rather than corrupt the clip
        const RECT rc = gdiRect(clip);
        // NULLREGION (0) or an error means no drawable area; restore and skip.
        if (IntersectClipRect(dc, rc.left, rc.top, rc.right, rc.bottom) <= 0) {
            RestoreDC(dc, savedDc);
            return;
        }
    }
    const COLORREF rgb = RGB(cmd.color.r, cmd.color.g, cmd.color.b);
    switch (cmd.type) {
    case CtPaintCmdType::kFillRect: {
        HBRUSH brush = CreateSolidBrush(rgb);
        if (brush) {
            const CtRect rect =
                hasClip ? clip
                        : crisp::ui::detail::CtPaintRaster::clipRect(
                              cmd.rect, surface, false, CtRect{});
            RECT rc = gdiRect(rect);
            FillRect(dc, &rc, brush);
            DeleteObject(brush);
        }
        break;
    }
    case CtPaintCmdType::kDrawText:
        drawTextGdi(dc, cmd, surface, clip, hasClip);
        break;
    case CtPaintCmdType::kDrawLine: {
        HPEN pen = CreatePen(PS_SOLID,
                             cmd.thickness < 1 ? 1 : cmd.thickness, rgb);
        if (pen) {
            HGDIOBJ old = SelectObject(dc, pen);
            MoveToEx(dc, cmd.origin.x, cmd.origin.y, nullptr);
            LineTo(dc, cmd.end.x, cmd.end.y);
            SelectObject(dc, old);
            DeleteObject(pen);
        }
        break;
    }
    case CtPaintCmdType::kFillEllipse: {
        HBRUSH brush = CreateSolidBrush(rgb);
        if (brush) {
            HGDIOBJ oldBrush = SelectObject(dc, brush);
            HGDIOBJ oldPen = SelectObject(dc, GetStockObject(NULL_PEN));
            RECT rc = gdiRect(cmd.rect);
            Ellipse(dc, rc.left, rc.top, rc.right, rc.bottom);
            SelectObject(dc, oldPen);
            SelectObject(dc, oldBrush);
            DeleteObject(brush);
        }
        break;
    }
    case CtPaintCmdType::kDrawArc:
        assert(false && "kDrawArc is implemented in UI8 W1-d");
        break;
    default:
        assert(false && "CtPaintBackendGdi: unknown paint command");
        break;
    }
    if (hasClip)
        RestoreDC(dc, savedDc);
}

} // namespace

namespace crisp::ui {

CtPaintBackendGdi::CtPaintBackendGdi(HWND hwnd) : m_hwnd(hwnd) {
    if (!m_hwnd)
        return;
    // KNOWN LIMITATION (registered): the memory DC + m_size are created at
    // construction from the then-current client rect; window RESIZE is NOT
    // handled (no WM_SIZE path) - present() validates against the stale
    // m_size. UI3 positions this backend as the platform-layer smoke
    // deliverable (05 sec. 4.2.2); resize support belongs to UI4.
    m_windowDc = GetDC(m_hwnd);
    RECT client{};
    GetClientRect(m_hwnd, &client);
    m_size = CtSize{client.right - client.left, client.bottom - client.top};
    if (m_windowDc && !m_size.isEmpty()) {
        m_memDc = CreateCompatibleDC(m_windowDc);
        m_memBitmap = CreateCompatibleBitmap(m_windowDc, m_size.width,
                                             m_size.height);
        if (m_memDc && m_memBitmap) {
            m_oldBitmap = static_cast<HBITMAP>(
                SelectObject(m_memDc, m_memBitmap));
        }
    }
}

CtPaintBackendGdi::~CtPaintBackendGdi() {
    if (m_memDc && m_oldBitmap)
        SelectObject(m_memDc, m_oldBitmap);
    if (m_memBitmap)
        DeleteObject(m_memBitmap);
    if (m_memDc)
        DeleteDC(m_memDc);
    if (m_windowDc)
        ReleaseDC(m_hwnd, m_windowDc);
}

CtSize CtPaintBackendGdi::size() const noexcept {
    // Thread guard (UI3 sec. 5.4): debug abort / release empty size so the
    // painter's begin() refuses the session (same as PixelBuffer backend).
    if (!m_affinity.assertSameThread())
        return CtSize{};
    return m_size;
}

void CtPaintBackendGdi::submitCommands(const CtPaintCmd* cmds,
                                       std::size_t count) noexcept {
    // Thread rule (UI3 sec. 5.4): the backend is the surface and must be
    // driven on the UI thread only; debug abort / release no-op.
    if (!m_affinity.assertSameThread())
        return;
    // PA4: interface-level batch delivery. The command array is owned by
    // the painter and stays valid until the synchronous flush() that
    // follows end(). Executed in flush() - not copied (zero allocation).
    m_pendingCmds = cmds;
    m_pendingCount = count;
}

void CtPaintBackendGdi::flush(const CtRegion& damage) noexcept {
    // Thread rule (UI3 sec. 5.4): see submitCommands.
    if (!m_affinity.assertSameThread())
        return;
    if (!m_memDc)
        return;

    // Execute the pending command batch into the memory DC (the "real"
    // drawing, 05 sec. 4.2.2): kFillRect -> FillRect with a solid brush;
    // kDrawText -> DrawTextW with the resolved font. `damage` is a hint
    // in UI2 - the recorded commands are executed whole; the dirty-rect
    // optimization is a UI2 evolution point (O1).
    if (m_pendingCmds && m_pendingCount > 0) {
        const CtRect surface{0, 0, m_size.width, m_size.height};
        for (std::size_t i = 0; i < m_pendingCount; ++i)
            executeGdiCommand(m_memDc, m_pendingCmds[i], surface);
    }
    // The batch is single-use: clear the channel so a later flush without
    // a painter session executes nothing.
    m_pendingCmds = nullptr;
    m_pendingCount = 0;
    (void)damage;
}

bool CtPaintBackendGdi::present(const CtRect& rect) noexcept {
    // Thread rule (UI3 sec. 5.4): see submitCommands.
    if (!m_affinity.assertSameThread())
        return false;
    if (!m_memDc || !m_windowDc)
        return false;
    // Out-of-surface rect: report FAILURE (the store must NOT write
    // kPainted / clearDamage when present fails - J2 pairing precondition).
    // UNIFORM policy: any edge outside the surface is a failure (no
    // clamping - a clamped blit would claim success for a region the
    // surface never painted).
    if (rect.x < 0 || rect.y < 0 ||
        rect.right() > m_size.width || rect.bottom() > m_size.height ||
        rect.width <= 0 || rect.height <= 0)
        return false;
    return BitBlt(m_windowDc, rect.x, rect.y, rect.width, rect.height,
                  m_memDc, rect.x, rect.y, SRCCOPY) != 0;
}

bool CtPaintBackendGdi::fontMetrics(const CtFont& font,
                                    const std::u16string_view& text,
                                    CtPaintMetrics& out) const noexcept {
    // Thread rule (UI3 sec. 5.4): const entry but the GDI DC is stateful and
    // single-threaded; debug abort / release false.
    if (!m_affinity.assertSameThread())
        return false;
    // UI2 fixed-metric contract; GDI resolution via GetTextExtentPoint32W.
    if (!m_windowDc)
        return false;
    // On Windows wchar_t is UTF-16 (2 bytes), so the cast in
    // GetTextExtentPoint32W is the sanctioned platform mapping (B2:
    // Windows-only backend). createGdiFont builds a NUL-terminated
    // LOGFONTW from the family view without assuming NUL termination.
    HFONT hf = createGdiFont(font.pixelSize, font.family);
    if (!hf)
        return false;
    HGDIOBJ old = SelectObject(m_windowDc, hf);
    SIZE s{};
    const int len = static_cast<int>(text.size());
    const BOOL ok = GetTextExtentPoint32W(
        m_windowDc, reinterpret_cast<LPCWSTR>(text.data()), len, &s);
    SelectObject(m_windowDc, old);
    DeleteObject(hf);
    if (!ok)
        return false;  // metrics failed - report the capability as absent
    out.width = s.cx;
    out.height = s.cy;
    return true;
}

} // namespace crisp::ui
