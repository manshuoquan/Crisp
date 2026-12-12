#pragma once

// ct_tool_button.h - UI7 text-only tool button (crisp::ui).
// A semantic specialization of CtPushButton: same click/checkable/toggled
// state machine, no icon/menu/popup. Authoritative spec:
// docs/ui/18-ui7-basic-widgets-architecture.md D4.

#include <memory>
#include <string>

#include "ct_push_button.h"

namespace crisp::ui {

/// (UI7) Text-only tool button. Inherits push-button behavior unchanged;
/// the distinct type exists for DSL mapping and future visual refinement.
class CtToolButton final : public CtPushButton {
public:
    /// Sanctioned factory: create a tool button attached to `parent`.
    static std::shared_ptr<CtToolButton> create(
        const std::shared_ptr<CtWidgetBase>& parent,
        std::u16string text = {});

    /// Constructor used by create(); must not touch the object tree.
    explicit CtToolButton(const std::shared_ptr<CtWidgetBase>& parent,
                          std::u16string text);
};

} // namespace crisp::ui
