#pragma once

// ct_selection_changed_payload.h - CRISP-native strong-typed
// selection-changed payload (core layer, UI6). The semantic event emitted
// when a CtComboBox selects a list item (mouse pick or Enter confirmation;
// docs/ui/10-ui6-architecture.md section 3.4).
//
// Part of the CRISP project. ZERO Qt dependency, lives in the core library
// (src/event/). Value semantics. NOTE: the payload CARRIES a u16string
// (the `text` field) - this is NOT on the hot zero-allocation path (the
// event is emitted on a user selection action, one allocation per change,
// same precedent as CtTextChangedPayload).

#include <string>

#include "ct_event.h"    // CtEventTraits primary template (CRISP_EVENT_TYPE)
#include "ct_type_key.h" // CRISP_EVENT_TYPE macro

namespace crisp::input {

/// Strong-typed selection-changed payload (UI6): emitted when a CtComboBox
/// commits a selection. `index` is the selected item's index (0-based);
/// `text` the selected item's text (UTF-16; copied for the payload - user
/// edit action, not the hot path).
struct CtSelectionChangedPayload {
    int index = 0;         ///< the selected item index (0-based)
    std::u16string text;   ///< the selected item's text (UTF-16)
};

} // namespace crisp::input

/// EventTraits specialization - required by
/// CtEvent<CtSelectionChangedPayload>.
/// (File scope, OUTSIDE namespace crisp::input: the CRISP_EVENT_TYPE macro
/// opens `namespace crisp::event { ... }` itself, see ct_type_key.h.)
CRISP_EVENT_TYPE(crisp::input::CtSelectionChangedPayload, "UiSelectionChanged");
