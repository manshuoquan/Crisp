// ct_frame.cpp - UI8 W1-b CtFrame implementation (crisp::ui).
// Authoritative spec: docs/ui/20-ui8-atomic-widgets-architecture.md sec. 4.

#include "ct_frame.h"

#include <algorithm>

#include "ct_paint_backend.h"
#include "ct_painter.h"
#include "ct_style.h"
#include "ct_style_basic.h"   // defaultStyle() (UI5)

namespace crisp::ui {
namespace {

/// Fill the four edge rectangles of an axis-aligned border.
void paintBoxBorder(CtPainter& painter, const CtRect& rect,
                    const CtColor& border, int width) {
    const int w = std::min({width, rect.width, rect.height});
    painter.fillRect(CtRect{rect.x, rect.y, rect.width, w}, border);
    painter.fillRect(CtRect{rect.x, rect.bottom() - w, rect.width, w},
                     border);
    painter.fillRect(CtRect{rect.x, rect.y, w, rect.height}, border);
    painter.fillRect(CtRect{rect.right() - w, rect.y, w, rect.height},
                     border);
}

} // namespace (anonymous)

std::shared_ptr<CtFrame> CtFrame::create(
    const std::shared_ptr<CtWidgetBase>& parent, Shape shape,
    int lineWidth) {
    return CtWidgetBase::createWidget<CtFrame>(parent, shape, lineWidth);
}

CtFrame::CtFrame(const std::shared_ptr<CtWidgetBase>& parent, Shape shape,
                 int lineWidth)
    : CtWidgetBase(parent),
      m_shape(shape),
      m_lineWidth(lineWidth < 1
                      ? 1
                      : (lineWidth > kMaxFrameLineWidth ? kMaxFrameLineWidth
                                                        : lineWidth)) {}

void CtFrame::setShape(Shape shape) {
    if (!assertSameThread() || m_shape == shape)
        return;
    m_shape = shape;
    markDamage(geometry());
}

void CtFrame::setLineWidth(int lineWidth) {
    if (!assertSameThread())
        return;
    const int w = lineWidth < 1
                      ? 1
                      : (lineWidth > kMaxFrameLineWidth ? kMaxFrameLineWidth
                                                        : lineWidth);
    if (w == m_lineWidth)
        return;
    m_lineWidth = w;
    markDamage(geometry());
}

CtSize CtFrame::sizeHint(CtPaintBackend& backend) const noexcept {
    (void)backend;
    const CtSize frame = effectiveStyle().sizeHint(*this);
    if (m_shape == Shape::kHLine)
        return CtSize{frame.width, 2 * m_lineWidth + frame.height};
    if (m_shape == Shape::kVLine)
        return CtSize{2 * m_lineWidth + frame.width, frame.height};
    return CtSize{2 * m_lineWidth + frame.width,
                  2 * m_lineWidth + frame.height};
}

void CtFrame::paint(CtPainter& painter, const CtRect& rect) const {
    const CtStyle& s = effectiveStyle();
    const CtColor border = s.borderColor(*this);
    switch (m_shape) {
    case Shape::kNoFrame:
        break;
    case Shape::kBox:
        if (rect.isEmpty())
            break;
        painter.fillRect(rect, s.backgroundColor(*this));
        paintBoxBorder(painter, rect, border, m_lineWidth);
        break;
    case Shape::kPanel: {
        if (rect.isEmpty())
            break;
        painter.fillRect(rect, s.backgroundColor(*this));
        const int w = std::min({m_lineWidth, rect.width, rect.height});
        paintBoxBorder(painter, rect, border, w);
        // Raised-looking panel: a second inset outline (1px).
        if (rect.width > 2 * w && rect.height > 2 * w) {
            const CtRect inner{rect.x + w, rect.y + w,
                               rect.width - 2 * w, rect.height - 2 * w};
            paintBoxBorder(painter, inner, border, 1);
        }
        break;
    }
    case Shape::kHLine: {
        if (rect.isEmpty())
            break;
        const int y = rect.y + rect.height / 2;
        painter.drawLine(CtPoint{rect.x, y}, CtPoint{rect.right() - 1, y},
                         border, m_lineWidth);
        break;
    }
    case Shape::kVLine: {
        if (rect.isEmpty())
            break;
        const int x = rect.x + rect.width / 2;
        painter.drawLine(CtPoint{x, rect.y}, CtPoint{x, rect.bottom() - 1},
                         border, m_lineWidth);
        break;
    }
    }
}

} // namespace crisp::ui
