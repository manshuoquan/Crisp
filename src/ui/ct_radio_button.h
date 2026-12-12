#pragma once

// ct_radio_button.h - UI7 radio button (crisp::ui).
// Explicit checked state + optional exclusive coordination through
// CtButtonGroup. Authoritative spec:
// docs/ui/18-ui7-basic-widgets-architecture.md D5.

#include <memory>
#include <string>

#include "ct_extended_style_metrics.h"
#include "ct_widget_base.h"

namespace crisp::ui {
class CtButtonGroup; ///< fwd: radio holds a weak reference to its group
class CtPainter;     ///< fwd: paint() takes the owner-provided painter

/// (UI7) Radio button. Always checkable; a press on already-checked radio
/// produces no semantic event. Exclusivity is delegated to CtButtonGroup.
class CtRadioButton final : public CtWidgetBase {
public:
    /// Sanctioned factory: create a radio attached to `parent`, optionally
    /// joining `group`. The constructor never touches the object tree.
    static std::shared_ptr<CtRadioButton> create(
        const std::shared_ptr<CtWidgetBase>& parent,
        std::u16string text = {},
        const std::shared_ptr<CtButtonGroup>& group = {});

    /// Constructor used by create(); must not touch the object tree.
    explicit CtRadioButton(const std::shared_ptr<CtWidgetBase>& parent,
                           std::u16string text);

    /// True when this radio is checked.
    bool isChecked() const noexcept { return m_checked; }

    /// Set the checked state. A true transition notifies the group so
    /// other checked radios in the same group are cleared.
    void setChecked(bool checked);

    /// The current group (empty weak_ptr when ungrouped).
    std::weak_ptr<CtButtonGroup> group() const noexcept { return m_group; }

    /// Join another exclusive group (empty pointer detaches). Thread rule:
    /// must run on this radio's thread.
    void setGroup(const std::shared_ptr<CtButtonGroup>& group);

    /// Semantic event emitted when the checked state really changes.
    crisp::event::CtHandlerToken onToggled(
        crisp::event::CtHandler<crisp::input::CtToggledPayload> handler,
        std::string_view name = {}) {
        return bindToggledHandler(std::move(handler), name);
    }

    /// The radio text (UTF-16; empty = no text).
    std::u16string_view text() const noexcept { return m_text; }

    /// Set the radio text; triggers markDamage.
    void setText(std::u16string text);

    /// Preferred size from style frame + indicator + text metrics.
    CtSize sizeHint(CtPaintBackend& backend) const noexcept override;

    /// Paint into `painter` within `rect` (widget-local).
    void paint(CtPainter& painter, const CtRect& rect) const;

protected:
    /// A press inside the indicator checks the radio.
    void onMouseInput(const crisp::input::CtMousePayload& payload) override;

private:
    friend class CtButtonGroup; ///< remove() clears this radio's group ref

    CtRect indicatorRect(const CtRect& rect) const noexcept;
    int indicatorSize() const noexcept;
    void paintIndicator(CtPainter& painter, const CtRect& rect) const;

    /// Clear the group reference when it names `group`. Called by
    /// CtButtonGroup::remove() so a removed radio stops affecting its
    /// former group as well as being unaffected by it.
    void detachGroup(const CtButtonGroup* group) noexcept;

    std::weak_ptr<CtButtonGroup> m_group;
    std::u16string m_text;
    bool m_checked = false;
};

} // namespace crisp::ui
