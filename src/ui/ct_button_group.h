#pragma once

// ct_button_group.h - UI7 exclusive radio-button group (crisp::ui).
// A non-widget coordinator analogous to CtFocusChain: weak references only,
// explicit UI-thread affinity, no global mutable state.
// Authoritative spec: docs/ui/18-ui7-basic-widgets-architecture.md D5.

#include <memory>
#include <vector>

#include "event/ct_thread_affinity.h"

namespace crisp::ui {

class CtRadioButton; ///< fwd: the group coordinates radio checked states

/// (UI7) Exclusive group for CtRadioButton instances. The group never owns
/// its radios; each radio holds a weak_ptr back to the group. All mutating
/// operations assert the UI thread that created the group.
class CtButtonGroup final {
private:
    struct CtCreateKey; ///< opaque token; only create() can supply one

public:
    /// Create a group affined to the calling thread.
    static std::shared_ptr<CtButtonGroup> create();

    /// Construct with the private key (public so make_shared can call it).
    explicit CtButtonGroup(CtCreateKey) noexcept;

    CtButtonGroup(const CtButtonGroup&) = delete;
    CtButtonGroup& operator=(const CtButtonGroup&) = delete;

    /// True when the caller runs on the group thread (non-fatal check).
    bool isOnThread() const noexcept { return m_affinity.isOnThread(); }

    /// Register a radio. Duplicate owners are ignored; expired entries are
    /// skipped. Thread rule: must run on the group's thread.
    void add(const std::shared_ptr<CtRadioButton>& radio);

    /// Remove a radio by owner identity. Thread rule: group thread.
    void remove(const std::shared_ptr<CtRadioButton>& radio);

    /// Uncheck every other checked radio after `sender` became checked.
    /// Notification order is insertion order (deterministic for O4).
    /// Thread rule: group thread.
    void notifyChecked(const CtRadioButton* sender);

private:
    struct CtCreateKey {
        CtCreateKey() = default;
    };

    /// Assert that the caller owns this group (debug abort; release false).
    bool assertSameThread() const noexcept {
        return m_affinity.assertSameThread();
    }

    /// True when two weak pointers name the same owner, even if expired.
    static bool sameOwner(const std::weak_ptr<CtRadioButton>& lhs,
                          const std::weak_ptr<CtRadioButton>& rhs) noexcept;

    crisp::event::CtThreadAffinity m_affinity;
    std::vector<std::weak_ptr<CtRadioButton>> m_radios;
};

} // namespace crisp::ui
