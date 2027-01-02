#pragma once

// ct_slider.h - UI8 W1-b Qt QSlider counterpart (crisp::ui).
// Track click (bypasses step quantization) + thumb drag; bounded tick
// marks without labels (docs/ui/20 rev.3 sec. 4/4.1).

#include <cstdint>
#include <memory>

#include "ct_abstract_slider.h"

namespace crisp::ui {
class CtPainter; ///< fwd: paint() takes the owner-provided painter (UI5)

/// (UI8 W1-b) Slider - track click + thumb drag, explicit range/value.
class CtSlider : public CtAbstractSlider {
public:
    /// Track inset from each edge (px); trackW = width - 2 * trackInset.
    static constexpr int kTrackInsetPx = 8;
    /// Thumb half-width along the track axis (px).
    static constexpr int kThumbHalfPx = 2;

    /// Sanctioned factory (P5); the tree stores only a weak child ref.
    static std::shared_ptr<CtSlider> create(
        const std::shared_ptr<CtWidgetBase>& parent,
        Orientation orientation = Orientation::kHorizontal, int min = 0,
        int max = 100, int value = 0);

    /// Constructor used by createWidget (must not touch the object tree).
    explicit CtSlider(const std::shared_ptr<CtWidgetBase>& parent,
                      Orientation orientation, int min, int max, int value);

    /// The widget-local track rect (inset on the track axis).
    CtRect trackRect(const CtRect& rect) const noexcept;

    /// Preferred size from the effective style and fixed orientation.
    CtSize sizeHint(CtPaintBackend& backend) const noexcept override;
    /// Record groove, five bounded ticks and the thumb.
    void paint(CtPainter& painter, const CtRect& rect) const;

protected:
    void onMouseInput(const crisp::input::CtMousePayload& payload) override;
    CtRect thumbRectLocal(const CtRect& rect) const noexcept override;

private:
    /// Map a track-axis coordinate to a clamped integer value
    /// (round half away from zero, bypasses singleStep/pageStep).
    int trackValueAt(int pos, const CtRect& local) const noexcept;
    /// Track-axis center coordinate of the current value.
    int thumbCenter(const CtRect& rect) const noexcept;
    /// Track-axis coordinate of a widget-local mouse payload.
    int axisPos(const crisp::input::CtMousePayload& payload) const noexcept;

    bool m_dragging = false;
};

} // namespace crisp::ui
