#pragma once

// ct_toggled_payload.h - CRISP-native strong-typed toggled payload (core
// layer, UI6). The semantic event emitted when a CtCheckBox changes its
// checked state (docs/ui/10-ui6-architecture.md section 3.4).
//
// Part of the CRISP project. ZERO Qt dependency, lives in the core library
// (src/event/). Value semantics, hot-path zero allocation (stored by value
// inside CtEvent<CtToggledPayload>).

#include "ct_event.h"    // CtEventTraits primary template (CRISP_EVENT_TYPE)
#include "ct_type_key.h" // CRISP_EVENT_TYPE macro

namespace crisp::input {

/// Strong-typed toggled payload (UI6): emitted when a CtCheckBox switches
/// between checked/unchecked (click toggle or setChecked). `checked` is
/// the NEW state after the change.
struct CtToggledPayload {
    bool checked = false; ///< the new checked state (true = checked)
};

} // namespace crisp::input

/// EventTraits specialization - required by CtEvent<CtToggledPayload>.
/// (File scope, OUTSIDE namespace crisp::input: the CRISP_EVENT_TYPE macro
/// opens `namespace crisp::event { ... }` itself, see ct_type_key.h.)
CRISP_EVENT_TYPE(crisp::input::CtToggledPayload, "UiToggled");
