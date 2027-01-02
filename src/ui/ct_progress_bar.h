#pragma once

// ct_progress_bar.h - UI8 W1-b Qt QProgressBar counterpart (crisp::ui).
// Range/value + ASCII percentage text; no animation or busy indicator
// (docs/ui/20 rev.3 sec. 4).

#include <memory>

#include "ct_widget_base.h"

namespace crisp::ui {
class CtPainter; ///< fwd: paint() takes the owner-provided painter (UI5)

/// (UI8 W1-b) Progress bar - integer range/value + deterministic text.
class CtProgressBar : public CtWidgetBase {
public:
    /// Sanctioned factory (P5); the tree stores only a weak child ref.
    static std::shared_ptr<CtProgressBar> create(
        const std::shared_ptr<CtWidgetBase>& parent, int min = 0,
        int max = 100, int value = 0);

    /// Constructor used by createWidget (must not touch the object tree).
    explicit CtProgressBar(const std::shared_ptr<CtWidgetBase>& parent,
                           int min, int max, int value);

    /// Range minimum (read on the widget affinity thread).
    int minimum() const noexcept { return m_min; }
    /// Range maximum (read on the widget affinity thread).
    int maximum() const noexcept { return m_max; }
    /// Current clamped value (read on the widget affinity thread).
    int value() const noexcept { return m_value; }
    /// Whether the percentage text is painted.
    bool isTextVisible() const noexcept { return m_textVisible; }

    /// Set the range; normalizes swapped bounds and clamps the value.
    void setRange(int min, int max);
    /// Clamps to [min, max]; emits CtValueChangedPayload on change.
    void setValue(int value);
    /// Toggle the percentage text (marks damage on change).
    void setTextVisible(bool visible) noexcept;

    /// Semantic event: emitted when the value changes.
    crisp::event::CtHandlerToken onValueChanged(
        crisp::event::CtHandler<crisp::input::CtValueChangedPayload> handler,
        std::string_view name = {}) {
        return bindValueChangedHandler(std::move(handler), name);
    }

    /// Deterministic ASCII percentage text ("0%".."100%", no locale).
    std::u16string percentageText() const noexcept;

    /// Preferred size from the effective style (no backend mutation).
    CtSize sizeHint(CtPaintBackend& backend) const noexcept override;
    /// Record groove, filled span and optional percentage text.
    void paint(CtPainter& painter, const CtRect& rect) const;

private:
    int m_min = 0;
    int m_max = 100;
    int m_value = 0;
    bool m_textVisible = true;
};

} // namespace crisp::ui
