#pragma once

// ct_double_value_changed_payload.h - CRISP-native strong-typed double
// value-changed payload (core layer, UI8 W1-c). Emitted when
// CtDoubleSpinBox commits a finite double value.
//
// Part of the CRISP project. ZERO Qt dependency, lives in src/event/.
// Value semantics, hot-path zero allocation (stored by value in CtEvent).

#include "ct_event.h"    // CtEventTraits primary template
#include "ct_type_key.h" // CRISP_EVENT_TYPE macro

namespace crisp::input {

/// Strong-typed double value-changed payload (UI8 slot 8).
struct CtDoubleValueChangedPayload {
    double value = 0.0; ///< the new finite value (NaN/Inf rejected)
};

} // namespace crisp::input

CRISP_EVENT_TYPE(crisp::input::CtDoubleValueChangedPayload,
                 "UiDoubleValueChanged");
