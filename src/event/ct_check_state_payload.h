#pragma once

// ct_check_state_payload.h - CRISP-native strong-typed check-state payload
// (core layer, UI7). The semantic event emitted when a tri-state check box
// changes its CtCheckState (docs/ui/18-ui7-basic-widgets-architecture.md D1).
//
// Part of the CRISP project. ZERO Qt dependency, lives in the core library
// (src/event/). Value semantics; hot-path zero allocation (stored by value
// inside CtEvent<CtCheckStatePayload>).

#include <cstdint>

#include "ct_event.h"    // CtEventTraits primary template (CRISP_EVENT_TYPE)
#include "ct_type_key.h" // CRISP_EVENT_TYPE macro

namespace crisp::input {

/// The three explicit check states of a tri-state check control (UI7).
/// Values are stable and used by the mode-agnostic O4 trace token.
enum class CtCheckState : std::uint8_t {
    kUnchecked = 0,
    kPartiallyChecked = 1,
    kChecked = 2,
};

/// Strong-typed check-state payload (UI7): emitted on every real state
/// change of a tri-state check control. `state` is the NEW state.
struct CtCheckStatePayload final {
    CtCheckState state = CtCheckState::kUnchecked; ///< the new check state
};

} // namespace crisp::input

/// EventTraits specialization - required by CtEvent<CtCheckStatePayload>.
/// (File scope, OUTSIDE namespace crisp::input: the macro opens
/// `namespace crisp::event { ... }` itself, see ct_type_key.h.)
CRISP_EVENT_TYPE(crisp::input::CtCheckStatePayload, "UiCheckStateChanged");
