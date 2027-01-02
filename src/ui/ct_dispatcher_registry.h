#pragma once

// ct_dispatcher_registry.h -- per-thread semantic-event dispatcher registry
// (crisp::ui, UI4). One CtDispatcher<SemanticEventSet> per affinity thread,
// lazily created on first use. UI4 widgets bind their semantic handlers
// (click/text-changed/focus) against the registry entry of their thread.
//
// Part of the CRISP project. Authoritative spec:
// docs/ui/03-rewrite-proposal.md sec. 4.4 (semantic events) + the event-system
// dispatcher contract (ct_dispatcher.h). Registry design: a deliberately
// small, explicit per-thread table -- the GUI-thread-only model means the
// registry is consulted on the UI thread (creation) and handlers fire on
// the same thread (affinity); the mutex guards the rare lazy-create race.

#include <memory>
#include <mutex>
#include <type_traits>
#include <unordered_map>
#include <variant>

#include "event/ct_check_state_payload.h"    // crisp::input::CtCheckStatePayload (UI7)
#include "event/ct_click_payload.h"      // crisp::input::CtClickPayload
#include "event/ct_date_time_changed_payload.h" // (UI8 slot 10)
#include "event/ct_dispatcher.h"         // crisp::event::CtDispatcher
#include "event/ct_double_value_changed_payload.h" // (UI8 slot 8)
#include "event/ct_event_set.h"          // crisp::event::CtEventSet
#include "event/ct_focus_payload.h"      // crisp::input::CtFocusPayload
#include "event/ct_key_sequence_changed_payload.h" // (UI8 slot 11)
#include "event/ct_scroll_changed_payload.h"  // crisp::input::CtScrollChangedPayload (UI6)
#include "event/ct_selection_changed_payload.h" // crisp::input::CtSelectionChangedPayload (UI6)
#include "event/ct_slider_moved_payload.h" // (UI8 slot 9)
#include "event/ct_text_changed_payload.h" // crisp::input::CtTextChangedPayload
#include "event/ct_thread_affinity.h"    // crisp::event::CtThreadId
#include "event/ct_toggled_payload.h"    // crisp::input::CtToggledPayload (UI6)
#include "event/ct_value_changed_payload.h" // (UI8 slot 7)

namespace crisp::ui {

/// The closed event set of UI4+UI6 semantic events (docs/ui/03-rewrite-
/// proposal.md sec. 4.4 + docs/ui/10-ui6-architecture.md sec. 3.4). The
/// dispatcher of this set carries the widget-level semantic payloads
/// ONLY -- raw input (CtMousePayload/CtKeyPayload) lives in the UI3
/// CtUiEventSet queue, never here. UI6 EXTENDS the set (append-only,
/// backward compatible -- the compile-time closed set grows, existing
/// payloads and callers are unchanged).
using CtSemanticEventSet = crisp::event::CtEventSet<
    crisp::input::CtClickPayload,
    crisp::input::CtTextChangedPayload,
    crisp::input::CtFocusPayload,
    crisp::input::CtToggledPayload,          ///< (UI6) checkbox toggle
    crisp::input::CtScrollChangedPayload,    ///< (UI6) scroll-bar value change
    crisp::input::CtSelectionChangedPayload, ///< (UI6) combo selection commit
    crisp::input::CtCheckStatePayload,       ///< (UI7) tri-state check change
    crisp::input::CtValueChangedPayload,        ///< (UI8 slot 7)
    crisp::input::CtDoubleValueChangedPayload,  ///< (UI8 slot 8)
    crisp::input::CtSliderMovedPayload,         ///< (UI8 slot 9)
    crisp::input::CtDateTimeChangedPayload,     ///< (UI8 slot 10)
    crisp::input::CtKeySequenceChangedPayload>; ///< (UI8 slot 11)

/// (UI7/UI8) Append-only guard: slots 0-6 are the UI4/UI6/UI7 types in
/// their historical order; UI8 appends slots 7-11 without moving any tail.
static_assert(std::is_same_v<
                  std::variant_alternative_t<0, CtSemanticEventSet::any_type>,
                  crisp::event::CtEvent<crisp::input::CtClickPayload>>,
              "slot 0 must remain CtClickPayload");
static_assert(std::is_same_v<
                  std::variant_alternative_t<1, CtSemanticEventSet::any_type>,
                  crisp::event::CtEvent<crisp::input::CtTextChangedPayload>>,
              "slot 1 must remain CtTextChangedPayload");
static_assert(std::is_same_v<
                  std::variant_alternative_t<2, CtSemanticEventSet::any_type>,
                  crisp::event::CtEvent<crisp::input::CtFocusPayload>>,
              "slot 2 must remain CtFocusPayload");
static_assert(std::is_same_v<
                  std::variant_alternative_t<3, CtSemanticEventSet::any_type>,
                  crisp::event::CtEvent<crisp::input::CtToggledPayload>>,
              "slot 3 must remain CtToggledPayload");
static_assert(std::is_same_v<
                  std::variant_alternative_t<4, CtSemanticEventSet::any_type>,
                  crisp::event::CtEvent<crisp::input::CtScrollChangedPayload>>,
              "slot 4 must remain CtScrollChangedPayload");
static_assert(std::is_same_v<
                  std::variant_alternative_t<5, CtSemanticEventSet::any_type>,
                  crisp::event::CtEvent<crisp::input::CtSelectionChangedPayload>>,
              "slot 5 must remain CtSelectionChangedPayload");
static_assert(std::is_same_v<
                  std::variant_alternative_t<6, CtSemanticEventSet::any_type>,
                  crisp::event::CtEvent<crisp::input::CtCheckStatePayload>>,
              "slot 6 must be CtCheckStatePayload");
static_assert(std::is_same_v<
                  std::variant_alternative_t<7, CtSemanticEventSet::any_type>,
                  crisp::event::CtEvent<crisp::input::CtValueChangedPayload>>,
              "slot 7 must be CtValueChangedPayload");
static_assert(std::is_same_v<
                  std::variant_alternative_t<8, CtSemanticEventSet::any_type>,
                  crisp::event::CtEvent<
                      crisp::input::CtDoubleValueChangedPayload>>,
              "slot 8 must be CtDoubleValueChangedPayload");
static_assert(std::is_same_v<
                  std::variant_alternative_t<9, CtSemanticEventSet::any_type>,
                  crisp::event::CtEvent<crisp::input::CtSliderMovedPayload>>,
              "slot 9 must be CtSliderMovedPayload");
static_assert(std::is_same_v<
                  std::variant_alternative_t<10, CtSemanticEventSet::any_type>,
                  crisp::event::CtEvent<crisp::input::CtDateTimeChangedPayload>>,
              "slot 10 must be CtDateTimeChangedPayload");
static_assert(std::is_same_v<
                  std::variant_alternative_t<11, CtSemanticEventSet::any_type>,
                  crisp::event::CtEvent<
                      crisp::input::CtKeySequenceChangedPayload>>,
              "slot 11 must be CtKeySequenceChangedPayload");
static_assert(std::variant_size_v<CtSemanticEventSet::any_type> == 12,
              "CtSemanticEventSet must contain exactly 12 payload slots");

/// (UI4) Look up the semantic dispatcher for the current thread, creating
/// it on first use (one per thread, shared across the thread's widgets).
/// Returns nullptr only on allocation failure (the registry is never
/// closed). Called on the widget's affinity thread by CtWidgetBase::
/// semanticDispatcher().
std::shared_ptr<crisp::event::CtDispatcher<CtSemanticEventSet>>
    semanticDispatcherForCurrentThread();

} // namespace crisp::ui
