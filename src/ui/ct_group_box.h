#pragma once

// ct_group_box.h - UI8 W1-b Qt QGroupBox counterpart (crisp::ui).
// Title + optional checkable indicator; paint, hit-test and O4 golden all
// share kGroupBoxIndicatorRect (docs/ui/20 rev.3 sec. 4).

#include <cstdint>
#include <memory>
#include <string>

#include "ct_geometry.h"
#include "ct_widget_base.h"

namespace crisp::ui {
class CtPainter; ///< fwd: paint() takes the owner-provided painter (UI5)

/// (UI8 W1-b) Single source of truth for the checkable indicator geometry
/// in WIDGET-LOCAL coordinates (paint / hit-test / O4 golden).
inline constexpr CtRect kGroupBoxIndicatorRect{4, 4, 16, 16};

/// (UI8 W1-b) Group box with a title and an optional checkable indicator.
class CtGroupBox : public CtWidgetBase {
public:
    /// Sanctioned factory (P5); the tree stores only a weak child ref.
    static std::shared_ptr<CtGroupBox> create(
        const std::shared_ptr<CtWidgetBase>& parent,
        std::u16string title = {}, bool checkable = false);

    /// Constructor used by createWidget (must not touch the object tree).
    explicit CtGroupBox(const std::shared_ptr<CtWidgetBase>& parent,
                        std::u16string title, bool checkable);

    /// Current title (read on the widget affinity thread).
    const std::u16string& title() const noexcept { return m_title; }
    /// Set the title (marks damage on change).
    void setTitle(std::u16string title);

    /// Whether the checkable indicator is enabled.
    bool isCheckable() const noexcept { return m_checkable; }
    /// Enable/disable the indicator; disabling clears the checked state.
    void setCheckable(bool checkable);

    /// Current checked state of the indicator.
    bool isChecked() const noexcept { return m_checked; }
    /// Set the checked state; emits CtToggledPayload on change.
    void setChecked(bool checked);

    /// Semantic event: emitted when the checked state changes.
    crisp::event::CtHandlerToken onToggled(
        crisp::event::CtHandler<crisp::input::CtToggledPayload> handler,
        std::string_view name = {}) {
        return bindToggledHandler(std::move(handler), name);
    }

    /// Preferred size from the effective style plus title/indicator lead.
    CtSize sizeHint(CtPaintBackend& backend) const noexcept override;
    /// Record the split top border, title and optional indicator.
    void paint(CtPainter& painter, const CtRect& rect) const;

protected:
    void onMouseInput(const crisp::input::CtMousePayload& payload) override;

private:
    void setCheckedInternal(bool checked);

    std::u16string m_title;
    bool m_checkable = false;
    bool m_checked = false;
};

} // namespace crisp::ui
