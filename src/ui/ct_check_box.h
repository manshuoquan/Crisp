#pragma once

// ct_check_box.h - UI6 checkbox (crisp::ui).
// EXPLICIT checked state machine (docs/ui/10-ui6-architecture.md section 3.1):
// the checked state is data, not a paint-time guess (P3/P8). The machine
// is pure logic: unit-testable without a platform; the checkbox never
// reads raw input directly - CtWidgetBase::dispatchInput forwards the
// click legs via onMouseInput.
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include <memory>
#include <string>

#include "ct_paint_types.h"  // kFixedLineHeightPx (sizeHint text metrics)
#include "ct_extended_style_metrics.h"
#include "ct_widget_base.h"
#include "event/ct_check_state_payload.h" // CtCheckState / CtCheckStatePayload (UI7)

namespace crisp::ui {
class CtPainter; ///< fwd: paint() takes the owner-provided painter (UI5)

/// (UI6) Checkbox - explicit checked/unchecked/disabled states (P3/P8).
/// A click inside the box toggles the checked state and emits the
/// CtToggledPayload semantic event. The box is drawn via the style's
/// extendedControlStyle (U6-D6); the label text is drawn with the
/// regular text palette.
class CtCheckBox : public CtWidgetBase {
public:
    /// Sanctioned factory (P5): create a checkbox attached to `parent`.
    static std::shared_ptr<CtCheckBox> create(
        const std::shared_ptr<CtWidgetBase>& parent,
        std::u16string text = {});

    /// Constructor used by the factory (P5: ctor must not touch the tree).
    explicit CtCheckBox(const std::shared_ptr<CtWidgetBase>& parent,
                        std::u16string text);

    /// The current bool checked state (explicit data, observable).
    /// True only for CtCheckState::kChecked; partial counts as unchecked.
    bool isChecked() const noexcept {
        return m_state == crisp::input::CtCheckState::kChecked;
    }

    /// The explicit three-state value (UI7). Observable state, not a
    /// paint-time guess.
    crisp::input::CtCheckState checkState() const noexcept { return m_state; }

    /// Set the three-state value. Emits CtCheckStatePayload on every real
    /// state change and CtToggledPayload when the bool checked value flips.
    void setCheckState(crisp::input::CtCheckState state);

    /// Set the bool checked state (two-state compatible entry point):
    /// true maps to kChecked, false maps to kUnchecked.
    void setChecked(bool checked);

    /// True when the tri-state click cycle is enabled.
    bool isTristate() const noexcept { return m_tristate; }

    /// Enable or disable the tri-state click cycle. Disabling from
    /// kPartiallyChecked collapses the state to kUnchecked (UI7 D2).
    void setTristate(bool enabled);

    /// The checkbox text (UTF-16; empty = no text).
    std::u16string_view text() const noexcept { return m_text; }

    /// Set the text; triggers markDamage (UI4: the owner relayouts via
    /// CtBoxLayout - the checkbox marks the damage itself).
    void setText(std::u16string text);

    /// Semantic event: emitted (typed) when the checked state changes
    /// (docs/ui/10-ui6-architecture.md section 3.1).
    crisp::event::CtHandlerToken onToggled(
        crisp::event::CtHandler<crisp::input::CtToggledPayload> handler,
        std::string_view name = {}) {
        return bindToggledHandler(std::move(handler), name);
    }

    /// (UI7) Semantic event emitted on every real CtCheckState change;
    /// fires BEFORE onToggled when both events apply.
    crisp::event::CtHandlerToken onCheckStateChanged(
        crisp::event::CtHandler<crisp::input::CtCheckStatePayload> handler,
        std::string_view name = {}) {
        return bindCheckStateChangedHandler(std::move(handler), name);
    }

    /// (UI6) Preferred size: the checkbox box (16x16) + text gap + the
    /// backend font metrics for the current text plus the style's frame
    /// contribution (U6-D6 formula).
    CtSize sizeHint(CtPaintBackend& backend) const noexcept override;

    /// Paint the checkbox into `painter` within `rect` (widget-local).
    /// The box is drawn via the style's extendedControlStyle (U6-D6);
    /// the label text via the regular text palette. The painter is
    /// PROVIDED by the owner (backing store - WARN-2 ruling).
    void paint(CtPainter& painter, const CtRect& rect) const;

protected:
    /// (UI6) The checkbox's own mouse-input hook: a press inside the box
    /// toggles the checked state and emits CtToggledPayload. Protected
    /// (P2-3 fix): input hooks are internal; the public entry is
    /// CtWidgetBase::dispatchInput.
    void onMouseInput(const crisp::input::CtMousePayload& payload) override;

private:
    /// The box geometry within `rect` (widget-local). THE single source of
    /// truth for the box: paint, sizeHint and the hit-test all go through
    /// it, so a style-chosen box size can never disagree with the input
    /// area (UI6 section 3.1).
    CtRect boxRect(const CtRect& rect) const noexcept;

    /// The effective box edge (px): the style's extendedControlStyle value,
    /// falling back to kCheckBoxBoxSizePx when a style leaves it at zero.
    int boxSize() const noexcept;

    /// Transition the explicit check state; marks damage on change and
    /// emits check-state first, toggled second when the bool flips. NOT
    /// noexcept: semantic handlers may throw.
    void setCheckStateInternal(crisp::input::CtCheckState next);

    /// The next state for a press, from the current state and tri-state flag.
    crisp::input::CtCheckState nextClickState() const noexcept;

    /// The checkbox text (UTF-16). Not on the hot path.
    std::u16string m_text;
    /// The explicit three-state value (UI7 D2).
    crisp::input::CtCheckState m_state = crisp::input::CtCheckState::kUnchecked;
    /// True when the tri-state click cycle is enabled.
    bool m_tristate = false;
};


} // namespace crisp::ui
