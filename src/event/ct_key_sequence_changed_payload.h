#pragma once

// ct_key_sequence_changed_payload.h - CRISP-native strong-typed key
// sequence changed payload (core layer, UI8 W1-e). Carries ASCII key
// names joined by '+' (e.g. "Ctrl+A"); no raw platform scan codes.
//
// Part of the CRISP project. ZERO Qt dependency, lives in src/event/.
// Value semantics; copying the u16string allocates on the COLD edit path
// only (docs/ui/20 sec. 3 cold-path allocation registration).

#include <string>

#include "ct_event.h"    // CtEventTraits primary template
#include "ct_type_key.h" // CRISP_EVENT_TYPE macro

namespace crisp::input {

/// Strong-typed key-sequence changed payload (UI8 slot 11).
struct CtKeySequenceChangedPayload {
    std::u16string sequence; ///< ASCII key names joined by '+'; empty = none
};

} // namespace crisp::input

CRISP_EVENT_TYPE(crisp::input::CtKeySequenceChangedPayload,
                 "UiKeySequenceChanged");
