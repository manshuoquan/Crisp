#pragma once

// CtFlatTable - a sorted flat map for the event dispatch tables (E1).
//
// Part of the CRISP event subsystem (crisp::event::detail). Replaces the three
// std::unordered_map<uint64_t, vector<Entry>> in CtDispatchTables with a
// cache-friendly, key-ordered vector. Optimized for SMALL key sets (event
// types <= 32) and read-heavy dispatch: find() is a binary search with no
// allocation; operator[] is a write-path-only ordered insert used on COW
// snapshots (docs/event-system/08-event-hardening-architecture.md §2).
//
// NOT a public API: this type lives in `detail` and is an implementation
// detail of CtDispatchTables (§3 D5).

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

namespace crisp::event::detail {

/// Sorted flat map: key-ordered vector of (key, value) slots, no duplicates.
/// Values are deep-copied with the table so COW snapshots stay independent.
template <typename V>
class CtFlatTable {
public:
    using Slot = std::pair<uint64_t, V>;
    using iterator = typename std::vector<Slot>::iterator;
    using const_iterator = typename std::vector<Slot>::const_iterator;

    /// Read path: binary search by key. Returns nullptr when absent.
    /// No heap allocation (docs §1.1 E1-G2).
    const V* find(uint64_t key) const noexcept {
        const auto it = std::lower_bound(
            m_slots.begin(), m_slots.end(), key,
            [](const Slot& slot, uint64_t k) { return slot.first < k; });
        return (it != m_slots.end() && it->first == key) ? &it->second : nullptr;
    }

    /// Write path (non-const COW copy ONLY): return the value for `key`,
    /// default-constructing it in sorted position if absent. An existing key
    /// returns its EXISTING value (never duplicates - docs §3 D6).
    V& operator[](uint64_t key) {
        const auto it = std::lower_bound(
            m_slots.begin(), m_slots.end(), key,
            [](const Slot& slot, uint64_t k) { return slot.first < k; });
        if (it != m_slots.end() && it->first == key)
            return it->second;
        return m_slots.insert(it, Slot{key, V{}})->second;
    }

    std::size_t size() const noexcept { return m_slots.size(); }

    iterator begin() noexcept { return m_slots.begin(); }
    iterator end() noexcept { return m_slots.end(); }
    const_iterator begin() const noexcept { return m_slots.begin(); }
    const_iterator end() const noexcept { return m_slots.end(); }

private:
    std::vector<Slot> m_slots; ///< sorted ascending by key, no duplicates
};

} // namespace crisp::event::detail
