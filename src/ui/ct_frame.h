#pragma once

// ct_frame.h - UI8 W1-b Qt QFrame counterpart (crisp::ui).
// Explicit shape + lineWidth state; no QSS, no frame shadow (docs/ui/20
// rev.3 sec. 4). Pure C++17, zero Qt/Win32 dependency.

#include <cstdint>
#include <memory>

#include "ct_widget_base.h"

namespace crisp::ui {
class CtPainter; ///< fwd: paint() takes the owner-provided painter (UI5)

/// (UI8 W1-b) Frame - box/panel border, horizontal/vertical line or none.
class CtFrame : public CtWidgetBase {
public:
    /// The frame shape (explicit enum, no runtime style parsing).
    enum class Shape : std::uint8_t {
        kNoFrame, ///< draw nothing
        kBox,     ///< background + border rectangle
        kPanel,   ///< background + border + inner inset outline
        kHLine,   ///< horizontal divider line
        kVLine,   ///< vertical divider line
    };

    /// Sanctioned factory (P5).
    static std::shared_ptr<CtFrame> create(
        const std::shared_ptr<CtWidgetBase>& parent,
        Shape shape = Shape::kBox, int lineWidth = 1);

    /// Constructor used by createWidget (must not touch the object tree).
    explicit CtFrame(const std::shared_ptr<CtWidgetBase>& parent,
                     Shape shape, int lineWidth);

    /// Current shape (no thread assertion: immutable read on UI thread).
    Shape shape() const noexcept { return m_shape; }
    /// Current clamp-border width (read on the widget affinity thread).
    int lineWidth() const noexcept { return m_lineWidth; }

    /// Set the shape (marks damage on change).
    void setShape(Shape shape);
    /// Set the border width (clamped to [1, kMaxFrameLineWidth], marks damage).
    void setLineWidth(int lineWidth);

    /// Preferred size from the effective style (no backend mutation).
    CtSize sizeHint(CtPaintBackend& backend) const noexcept override;
    /// Record the frame using the owner-provided painter (UI5 contract).
    void paint(CtPainter& painter, const CtRect& rect) const;

private:
    Shape m_shape = Shape::kBox;
    int m_lineWidth = 1;
};

/// Upper bound on a frame's line width (keeps border rectangles bounded).
inline constexpr int kMaxFrameLineWidth = 32;

} // namespace crisp::ui
