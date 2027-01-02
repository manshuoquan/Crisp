#pragma once

// ct_slider_moved_payload.h - CRISP-native strong-typed slider-moved
// payload (core layer, UI8 W1-b). Emitted ONLY on drag (programmatic
// setValue / track click emit CtValueChangedPayload instead).
//
// Part of the CRISP project. ZERO Qt dependency, lives in src/event/.
// Value semantics, hot-path zero allocation (stored by value in CtEvent).

#include "ct_event.h"    // CtEventTraits primary template
#include "ct_type_key.h" // CRISP_EVENT_TYPE macro

namespace crisp::input {

/// Strong-typed drag-moved payload (UI8 slot 9).
struct CtSliderMovedPayload {
    int value = 0; ///< the dragged value (clamped to [min, max])
};

} // namespace crisp::input

CRISP_EVENT_TYPE(crisp::input::CtSliderMovedPayload, "UiSliderMoved");
