#pragma once

// ct_date_time_changed_payload.h - CRISP-native strong-typed date-time
// changed payload (core layer, UI8 W1-e). Carries pure Gregorian parts
// with no locale or timezone dependency (docs/ui/20 sec. 4.1).
//
// Part of the CRISP project. ZERO Qt dependency, lives in src/event/.
// Value semantics, hot-path zero allocation (stored by value in CtEvent).

#include "ct_event.h"    // CtEventTraits primary template
#include "ct_type_key.h" // CRISP_EVENT_TYPE macro

namespace crisp::input {

/// Pure Gregorian date/time value (year [1900, 2100], month [1, 12],
/// day [1, monthDays], hour [0, 23], minute/second [0, 59]).
struct CtDateTimeParts {
    int year = 1900;
    int month = 1;
    int day = 1;
    int hour = 0;
    int minute = 0;
    int second = 0;
};

/// Strong-typed date-time changed payload (UI8 slot 10).
struct CtDateTimeChangedPayload {
    CtDateTimeParts parts; ///< the new date/time parts
};

} // namespace crisp::input

CRISP_EVENT_TYPE(crisp::input::CtDateTimeChangedPayload, "UiDateTimeChanged");
