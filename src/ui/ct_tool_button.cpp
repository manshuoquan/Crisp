// ct_tool_button.cpp - UI7 text-only tool button implementation.
// Authoritative spec: docs/ui/18-ui7-basic-widgets-architecture.md D4.

#include "ct_tool_button.h"

#include <utility>

namespace crisp::ui {

std::shared_ptr<CtToolButton> CtToolButton::create(
    const std::shared_ptr<CtWidgetBase>& parent, std::u16string text) {
    return CtWidgetBase::createWidget<CtToolButton>(parent, std::move(text));
}

CtToolButton::CtToolButton(const std::shared_ptr<CtWidgetBase>& parent,
                           std::u16string text)
    : CtPushButton(parent, std::move(text)) {}

} // namespace crisp::ui
