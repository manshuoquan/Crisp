// ct_dispatcher.cpp — non-template CtDispatcherBase implementation.
//
// Part of the CRISP event subsystem (crisp::event). §5.3: non-template
// mechanisms live in .cpp files. COW unregister paths, the token-state
// registry and the destructor's alive-flip (§9.2 契约 #1).

#include "ct_dispatcher.h"

#include <algorithm>

namespace crisp::event {

void CtDispatcherBase::beginBatch() {
    std::lock_guard<std::mutex> lock(m_writeMutex);
    assert(!m_batchActive &&
           "CtDispatcherBase: nested beginBatch() is not supported");
    if (m_batchActive)
        return; // release: ignore nested beginBatch()
    m_batchActive = true;
}

void CtDispatcherBase::endBatch() {
    std::lock_guard<std::mutex> lock(m_writeMutex);
    if (!m_batchActive)
        return; // no-op: unmatched endBatch()
    m_batchActive = false;
    if (m_batchTables) {
        ++m_batchTables->version;
        publish(std::move(m_batchTables)); // single atomic_store for the batch
    }
}

std::shared_ptr<detail::CtDispatchTables>
CtDispatcherBase::writableTablesLocked() {
    if (m_batchActive) {
        if (!m_batchTables)
            m_batchTables = std::make_shared<detail::CtDispatchTables>(*snapshot());
        return m_batchTables;
    }
    return std::make_shared<detail::CtDispatchTables>(*snapshot());
}

void CtDispatcherBase::commitWriteLocked(
    std::shared_ptr<detail::CtDispatchTables> tables) {
    if (m_batchActive)
        return; // staged in m_batchTables; endBatch() publishes once
    ++tables->version;
    publish(std::move(tables));
}

void CtDispatcherBase::rollbackWriteLocked(CtHandlerId id,
                                           bool hadBatchTables) noexcept {
    // If this write created the batch's staging snapshot, discard it so
    // endBatch() cannot publish an unchanged clone (and bump version).
    if (m_batchActive && !hadBatchTables)
        m_batchTables.reset();

    // Remove the orphan token state for `id` if makeTokenState() succeeded
    // before a later step threw. Its weak_ptr expires with the local state.
    m_tokenStates.erase(
        std::remove_if(m_tokenStates.begin(), m_tokenStates.end(),
                       [id](const std::weak_ptr<detail::CtTokenState>& s) {
                           auto state = s.lock();
                           return state && state->id == id;
                       }),
        m_tokenStates.end());
}

uint64_t CtDispatcherBase::nextDispatcherId() noexcept {
    static std::atomic<uint64_t> s_nextId{1};
    return s_nextId.fetch_add(1, std::memory_order_relaxed);
}

CtDispatcherBase::CtDispatcherBase()
    : m_dispatcherId(nextDispatcherId()) {}

CtDispatcherBase::~CtDispatcherBase() {
#if !defined(NDEBUG)
    assert(m_inDispatch == 0 &&
           "CtDispatcherBase: destroyed while a dispatch is in progress");
#endif
    // §9.2 契约 #1: flip alive=false + clear owner for EVERY token while
    // holding m_writeMutex — the same mutex the token destructor's
    // unregister path locks, closing the "token read alive=true ->
    // dispatcher mid-destruction" race.
    std::lock_guard<std::mutex> lock(m_writeMutex);
    for (const auto& weakState : m_tokenStates) {
        if (auto state = weakState.lock()) {
            state->alive.store(false, std::memory_order_seq_cst);
            state->owner.reset();
        }
    }
    m_tokenStates.clear();
}

void CtDispatcherBase::unregisterHandler(CtHandlerId id) {
    std::lock_guard<std::mutex> lock(m_writeMutex);

    const bool hadBatchTables = static_cast<bool>(m_batchTables);
    auto tables = writableTablesLocked();
    bool removed = false;
    for (auto& kv : tables->handlers) {
        auto& vec = kv.second;
        const auto before = vec.size();
        vec.erase(std::remove_if(vec.begin(), vec.end(),
                                 [id](const detail::CtDispatchTables::HandlerEntry& e) {
                                     return e.id == id;
                                 }),
                  vec.end());
        removed = removed || (vec.size() != before);
    }
    for (auto& kv : tables->filters) {
        auto& vec = kv.second;
        const auto before = vec.size();
        vec.erase(std::remove_if(vec.begin(), vec.end(),
                                 [id](const detail::CtDispatchTables::FilterEntry& e) {
                                     return e.id == id;
                                 }),
                  vec.end());
        removed = removed || (vec.size() != before);
    }
    for (auto& kv : tables->observers) {
        auto& vec = kv.second;
        const auto before = vec.size();
        vec.erase(std::remove_if(vec.begin(), vec.end(),
                                 [id](const detail::CtDispatchTables::ObserverEntry& e) {
                                     return e.id == id;
                                 }),
                  vec.end());
        removed = removed || (vec.size() != before);
    }

    if (!removed) {
        // Avoid leaving a lazily created empty staging snapshot that would
        // cause a spurious publish at endBatch().
        if (m_batchActive && !hadBatchTables)
            m_batchTables.reset();
        return; // id not found (already unregistered): no publish
    }

    commitWriteLocked(std::move(tables));

    // Remove this token's weak state from the registry (it is dead now).
    m_tokenStates.erase(
        std::remove_if(m_tokenStates.begin(), m_tokenStates.end(),
                       [id](const std::weak_ptr<detail::CtTokenState>& s) {
                           auto state = s.lock();
                           return state && state->id == id;
                       }),
        m_tokenStates.end());
}

void CtDispatcherBase::unregisterReceiver(uint64_t receiverObjectId) {
    std::lock_guard<std::mutex> lock(m_writeMutex);

    const bool hadBatchTables = static_cast<bool>(m_batchTables);
    auto tables = writableTablesLocked();
    bool removed = false;
    for (auto& kv : tables->handlers) {
        auto& vec = kv.second;
        const auto before = vec.size();
        vec.erase(std::remove_if(vec.begin(), vec.end(),
                                 [receiverObjectId](const detail::CtDispatchTables::HandlerEntry& e) {
                                     auto target = e.receiver.lock();
                                     return target &&
                                            target->objectId() == receiverObjectId;
                                 }),
                  vec.end());
        removed = removed || (vec.size() != before);
    }

    if (!removed) {
        if (m_batchActive && !hadBatchTables)
            m_batchTables.reset();
        return;
    }

    commitWriteLocked(std::move(tables));
}

std::shared_ptr<detail::CtTokenState> CtDispatcherBase::makeTokenState(CtHandlerId id) {
    auto state = std::make_shared<detail::CtTokenState>();
    state->id = id;
    state->alive.store(true, std::memory_order_seq_cst);
    state->owner = weak_from_this(); // shared_ptr ownership is mandatory (§7.8)
    m_tokenStates.push_back(state);
    return state;
}

} // namespace crisp::event
