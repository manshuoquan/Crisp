#pragma once

// ct_value_changed_payload.h - CRISP-native strong-typed value-changed
// payload (core layer, UI8 W1-b). Emitted when an integer-valued control
// (CtSlider / CtProgressBar / CtSpinBox / CtDial) changes its value.
//
// Part of the CRISP project. ZERO Qt dependency, lives in src/event/.
// Value semantics, hot-path zero allocation (stored by value in CtEvent).

#include "ct_event.h"    // CtEventTraits primary template
#include "ct_type_key.h" // CRISP_EVENT_TYPE macro

namespace crisp::input {

/// Strong-typed integer value-changed payload (UI8 slot 7).
struct CtValueChangedPayload {
    int value = 0; ///< the new value
};

} // namespace crisp::input

/// EventTraits specialization (outside namespace crisp::input: the macro
/// opens namespace crisp::event itself, see ct_type_key.h).
CRISP_EVENT_TYPE(crisp::input::CtValueChangedPayload, "UiValueChanged");
