#pragma once

// ct_scroll_changed_payload.h - CRISP-native strong-typed scroll-changed
// payload (core layer, UI6). The semantic event emitted when a CtScrollBar
// changes its value (drag or key stepping; docs/ui/10-ui6-architecture.md
// section 3.4).
//
// Part of the CRISP project. ZERO Qt dependency, lives in the core library
// (src/event/). Value semantics, hot-path zero allocation (stored by value
// inside CtEvent<CtScrollChangedPayload>).

#include "ct_event.h"    // CtEventTraits primary template (CRISP_EVENT_TYPE)
#include "ct_type_key.h" // CRISP_EVENT_TYPE macro

namespace crisp::input {

/// Strong-typed scroll-changed payload (UI6): emitted when a CtScrollBar's
/// value changes (thumb drag or key stepping). Carries the new value and
/// the current range so handlers can translate it to a content offset
/// without re-querying the bar.
struct CtScrollChangedPayload {
    int value = 0; ///< the new value (clamped to [min, max])
    int min = 0;   ///< the range minimum (unchanged by the event)
    int max = 0;   ///< the range maximum (unchanged by the event)
};

} // namespace crisp::input

/// EventTraits specialization - required by CtEvent<CtScrollChangedPayload>.
/// (File scope, OUTSIDE namespace crisp::input: the CRISP_EVENT_TYPE macro
/// opens `namespace crisp::event { ... }` itself, see ct_type_key.h.)
CRISP_EVENT_TYPE(crisp::input::CtScrollChangedPayload, "UiScrollChanged");
