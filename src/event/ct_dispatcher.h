#pragma once

// CtDispatcher: type-safe synchronous event dispatcher (M1 sync core).
//
// Part of the CRISP project. Implements docs/event-system/04-event-system-
// redesign.md §7.8 + §6.5 + §8: COW dispatch tables, the fixed pipeline
// observers(pre) -> filters -> handlers -> observers(post), and the
// send/broadcast entry points. Replaces v0's mutable-table dispatcher.

#include <cassert>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "ct_flat_table.h"     // E1: flat dispatch tables (detail)
#include "ct_event.h"
#include "ct_event_set.h"        // CtEventSet, CtAnyEvent
#include "ct_handler_token.h"    // CtHandlerId, CtHandlerToken, CtHandlerPriority
#include "ct_receiver.h"         // CtReceiver, CtHandler, CtFilter, CtObserver
#include "ct_dispatch_context.h" // CtDispatchContext
#include "ct_thread_affinity.h"  // CtThreadAffinity, CtThreadId (Rev 5, N-13)
#include "ct_trace.h"            // CtTrace, CtTracePhase
#include "ct_type_key.h"         // CtTypeKey
#include "ct_queue.h"            // CtPendingEventBase, CtQueueBase (M2: full
                                 // type now available for dispatchAny/post —
                                 // §12.1 step 9; queue never includes this
                                 // header, so the include graph stays acyclic)

namespace crisp::event::detail {

/// Type-erased registration callbacks (Rev 7, P2-1 + Rev 8, P1-1 — precise
/// definitions so the coder need not guess; signatures ALIGN with §5.2's
/// public aliases). All are std::function wrappers built ONCE at
/// registration time (write path, allocation allowed); dispatch invokes them
/// with a pointer cast back to the concrete CtEvent<T> — the SAME disciplined
/// cast as §6.5's key-match assert (§8.1/§8.2 never call them otherwise).
///   - ErasedHandler:  void(void* event)            — event = CtEvent<T>*
///   - ErasedFilter:   bool(void* event)            — event = CtEvent<T>*
///   - ErasedObserver: void(const void* event, const CtDispatchContext& ctx)
///                                                   — event = const CtEvent<T>*
using ErasedHandler = std::function<void(void*)>;
using ErasedFilter = std::function<bool(void*)>;
using ErasedObserver = std::function<void(const void*, const CtDispatchContext&)>;

/// One immutable snapshot of all registration tables.
/// Read-only during dispatch; replaced wholesale on mutation (COW, §6.5).
struct CtDispatchTables {
    struct HandlerEntry {
        std::weak_ptr<CtReceiver> receiver;   ///< target receiver (or null = broadcast)
        detail::ErasedHandler fn;             ///< type-erased callable (safe, §6.5)
        CtHandlerId id = 0;                   ///< unique registration id (order key)
        CtHandlerPriority priority{CtHandlerPriority::kNormal};
        std::string name;                     ///< owned registration name (no dangling view)
    };
    struct FilterEntry {
        detail::ErasedFilter fn;
        uint64_t filterSeq = 0;               ///< user-assigned deterministic order
        CtHandlerId id = 0;
        std::string name;                     ///< owned registration name (no dangling view)
    };
    struct ObserverEntry {
        detail::ErasedObserver fn;
        CtHandlerId id = 0;
        std::string name;                     ///< owned registration name (no dangling view)
    };

    // E1: sorted flat tables (docs 08 §2). Key = CtTypeKey<T>::value().
    // CtFlatTable's pair-iterator keeps .cpp's `kv.second` loops unchanged.
    detail::CtFlatTable<std::vector<HandlerEntry>> handlers;
    detail::CtFlatTable<std::vector<FilterEntry>>  filters;
    detail::CtFlatTable<std::vector<ObserverEntry>> observers;
    uint64_t version = 0;               ///< bumped on every publish
};

/// Per-type dispatch view resolved ONCE from an immutable COW snapshot
/// (single-thread dispatch optimization, section 8.1 Step 2). The whole
/// pipeline observes the same snapshot, so re-running CtFlatTable::find() in
/// every stage (up to 6 binary searches per send) is redundant; resolving the
/// three entry vectors once per event cuts lookups to 3 with zero allocation
/// and no change to COW/observability semantics.
/// Lifetime: view pointers are valid only while the caller's
/// shared_ptr<const CtDispatchTables> is alive (section 8.4).
struct CtDispatchView {
    const std::vector<CtDispatchTables::HandlerEntry>* handlers = nullptr;
    const std::vector<CtDispatchTables::FilterEntry>* filters = nullptr;
    const std::vector<CtDispatchTables::ObserverEntry>* observers = nullptr;
    std::size_t handlerCount = 0;  ///< live handler count for this type (7.9 #5)

    /// Resolve the three per-type entry vectors from an immutable snapshot.
    static CtDispatchView resolve(const CtDispatchTables* tables,
                                  uint64_t key) noexcept {
        assert(tables != nullptr);
        CtDispatchView view;
        view.handlers = tables->handlers.find(key);
        view.filters = tables->filters.find(key);
        view.observers = tables->observers.find(key);
        view.handlerCount = view.handlers ? view.handlers->size() : 0;
        return view;
    }
};

} // namespace crisp::event::detail

namespace crisp::event {

/// Non-template base of the dispatcher (Rev 7, P2-1): holds the COW tables,
/// the write mutex, token states, the sequence counter and the trace store.
/// Templated CtDispatcher<EventSet> derives from it to reuse this machinery.
///
/// Ownership rule (MANDATORY, Rev 10, P2-3): a CtDispatcher MUST be created
/// via std::make_shared and held by shared_ptr. CtDispatcherBase inherits
/// enable_shared_from_this; makeTokenState() relies on shared_from_this() —
/// a stack-allocated dispatcher throws std::bad_weak_ptr on the first
/// addHandler. Stack/new construction is a contract violation.
class CtDispatcherBase : public std::enable_shared_from_this<CtDispatcherBase> {
public:
    CtDispatcherBase();
    virtual ~CtDispatcherBase();

    CtDispatcherBase(const CtDispatcherBase&) = delete;
    CtDispatcherBase& operator=(const CtDispatcherBase&) = delete;

    /// The trace store of this dispatcher (observability, §7.9).
    CtTrace& trace() noexcept { return m_trace; }

    /// Dispatcher-owned thread affinity (§8.2 Step 1 base for broadcast).
    bool isOnThread() const noexcept { return m_affinity.isOnThread(); }

    /// Assert the calling thread owns this dispatcher (§7.14). Debug: abort.
    /// Release: returns false so callers degrade (send/broadcast Step 1).
    bool assertSameThread() const noexcept { return m_affinity.assertSameThread(); }

    /// (P2 #8) Begin a registration batch: all add*/unregister during the
    /// batch mutate ONE staging snapshot; endBatch() publishes it with a
    /// single atomic_store and a single version bump, turning startup O(N^2)
    /// COW into O(N) + 1 publish. Must be paired with endBatch(); like all
    /// add*/unregister paths it is guarded by m_writeMutex (any thread safe,
    /// typically the owning thread at startup). Nested beginBatch() is
    /// rejected (debug assert; release no-op).
    void beginBatch();

    /// (P2 #8) Publish all staged changes since beginBatch() with one
    /// atomic_store and one version increment. No-op if no batch is active.
    /// Staged registrations are invisible to dispatch until endBatch().
    void endBatch();

    /// (P2 #8) Whether a registration batch is currently active (relaxed read;
    /// safe to query from any thread, no lock required).
    bool isBatching() const noexcept {
        return m_batchActive.load(std::memory_order_relaxed);
    }

protected:
    /// (P2 #8) Obtain the mutable tables for one write under m_writeMutex.
    /// In batch mode returns the single staging snapshot (lazily cloned from
    /// the published tables on first write); otherwise returns a fresh COW
    /// clone of the published snapshot.
    std::shared_ptr<detail::CtDispatchTables> writableTablesLocked();

    /// (P2 #8) Finish one write under m_writeMutex. In batch mode defers the
    /// publish and version bump to endBatch(); otherwise bumps version and
    /// publishes immediately. Moves `tables` to avoid an extra refcount op.
    void commitWriteLocked(std::shared_ptr<detail::CtDispatchTables> tables);

    /// (P2 #8) Undo a write that threw after writableTablesLocked(): remove
    /// any staged entry and token state for `id`, and discard a staging
    /// snapshot created by this write (hadBatchTables == false) so endBatch()
    /// cannot publish an unchanged clone. Caller holds m_writeMutex.
    void rollbackWriteLocked(CtHandlerId id, bool hadBatchTables) noexcept;

    /// (P2 #8) RAII guard for one add* write: constructed after locking
    /// m_writeMutex with hadBatchTables captured. If the write throws before
    /// commit(), rollbackWriteLocked() clears any orphan token state or
    /// staging snapshot. Caller must hold m_writeMutex for the guard's lifetime.
    class CtWriteRollback {
    public:
        CtWriteRollback(CtDispatcherBase& base, CtHandlerId id,
                        bool hadBatchTables) noexcept
            : m_base(base), m_id(id), m_hadBatchTables(hadBatchTables) {}
        ~CtWriteRollback() noexcept {
            if (!m_committed)
                m_base.rollbackWriteLocked(m_id, m_hadBatchTables);
        }
        CtWriteRollback(const CtWriteRollback&) = delete;
        CtWriteRollback& operator=(const CtWriteRollback&) = delete;
        void commit() noexcept { m_committed = true; }

    private:
        CtDispatcherBase& m_base;
        CtHandlerId m_id;
        bool m_hadBatchTables;
        bool m_committed = false;
    };
    /// Internal unregister path invoked by CtHandlerToken's destructor.
    /// Holds m_writeMutex; the caller already locked the owner weak_ptr
    /// (reference count holds the dispatcher alive, §9.2 契约 #1).
    void unregisterHandler(CtHandlerId id);

    /// (Rev 12, P2-A) Bulk unregister ALL Handler entries whose receiver
    /// matches receiverObjectId. Holds m_writeMutex, COW-publishes. Called
    /// by CtReceiver::unbindAll() (§7.5, §9.1 契约 #4) — the receiver is a
    /// friend (below) so it can reach this protected entry; NOT callable by
    /// application code directly.
    void unregisterReceiver(uint64_t receiverObjectId);

    /// Create the shared token state for one registration and track it
    /// (weakly) so the destructor can flip alive=false for every token.
    std::shared_ptr<detail::CtTokenState> makeTokenState(CtHandlerId id);

    /// Dispatch a type-erased pending event (M2 drain path, §7.11 契约 #2).
    /// Called by CtEventLoop::exec during drain; runs the §8.1/§8.2 pipeline
    /// on the pending event WITHOUT re-assigning its sequence (async events
    /// keep the queue-stamped enqueue order, §8.1 Step 3 async exception).
    /// The concrete templated CtDispatcher<EventSet> provides the real
    /// definition (§12.1 step 9) — this pure virtual is the erased entry.
    virtual void dispatchAny(CtPendingEventBase& pending) = 0;

    /// (Rev 17, P2 #7) Per-thread snapshot cache entry. Version-validated by
    /// m_publishVersion so repeated reads between publishes avoid the C++17
    /// std::atomic_load(shared_ptr) internal lock on the dispatch hot path.
    /// owner is a process-unique dispatcher id (never a raw `this` pointer),
    /// closing the address-reuse ABA across dispatcher destruction/recreation.
    /// Holds only an immutable tables object (weak receiver refs, no back
    /// reference to the dispatcher); user callbacks captured in that tables
    /// object may keep their own captures alive until overwritten/thread exit.
    /// Callback contract: registered callback captures must not assume prompt
    /// release when the dispatcher is destroyed; the last snapshot read on a
    /// long-lived thread can pin them until the next publish or thread exit.
    struct CtSnapshotCache {
        uint64_t owner = 0;
        uint64_t version = 0;
        std::shared_ptr<const detail::CtDispatchTables> tables;
    };

    /// COW snapshot access (§6.5). Fast path: if the calling thread's cached
    /// tables still belong to this dispatcher and match the monotonic
    /// m_publishVersion (acquire load), return a refcounted copy without
    /// std::atomic_load's internal lock. Slow path: std::atomic_load(&m_tables)
    /// and refresh the cache from tables->version. Coherent at the acquire load
    /// (read-read monotonicity + every result is a published snapshot); no data
    /// race under TSan.
    std::shared_ptr<const detail::CtDispatchTables> snapshot() const {
        static thread_local CtSnapshotCache cache;
        const uint64_t version = m_publishVersion.load(std::memory_order_acquire);
        if (cache.owner == m_dispatcherId && cache.version == version)
            return cache.tables;
        auto tables = std::atomic_load(&m_tables);
        cache.owner = m_dispatcherId;
        cache.version = tables->version;
        cache.tables = tables;
        return tables;
    }

    /// COW publish under m_writeMutex (write path only, §6.5). Stores the
    /// tables first, then publishes its version with release so snapshot()'s
    /// acquire load validates the new snapshot. Non-throwing.
    void publish(std::shared_ptr<const detail::CtDispatchTables> tables) noexcept {
        const uint64_t version = tables->version;
        std::atomic_store(&m_tables, std::move(tables));
        m_publishVersion.store(version, std::memory_order_release);
    }

    /// Allocate the next global registration id (monotonic, §6.1).
    static CtHandlerId nextHandlerId() noexcept {
        static std::atomic<CtHandlerId> s_nextId{1};
        return s_nextId.fetch_add(1);
    }

    std::mutex m_writeMutex;                          ///< guards registration/unregistration
    std::shared_ptr<const detail::CtDispatchTables> m_tables =
        std::make_shared<const detail::CtDispatchTables>(); ///< COW snapshot; atomic_load/store
    /// (Rev 17, P2 #7) Monotonic published version (release after atomic_store
    /// of m_tables, acquire in snapshot()). Enables the per-thread tables cache
    /// to skip std::atomic_load(shared_ptr)'s internal lock on the hot path.
    std::atomic<uint64_t> m_publishVersion{0};
    /// (Rev 17, P2 #7) Process-unique id assigned at construction; used as
    /// the ABA-safe owner key of the per-thread CtSnapshotCache.
    const uint64_t m_dispatcherId;
    static uint64_t nextDispatcherId() noexcept;
    CtThreadAffinity m_affinity;                      ///< dispatcher thread affinity (§7.8)
    CtTrace m_trace;
    /// (Rev 11, P1-2) SYNC sequence counter (§8.1/§8.2 Step 3). send/broadcast
    /// run on the dispatcher's OWNING thread only (dual assertion, Rev 11,
    /// P1-1), so a plain uint64_t is safe. Async events use the queue's
    /// m_seqCounter instead — this counter is never shared across threads.
    uint64_t m_nextSequence = 0;
    /// (Rev 6, P1-3) debug dispatch-depth guard (§9.2 契约 #3): in release
    /// (NDEBUG) the guard is an EMPTY member — zero overhead; in debug it is
    /// a real size_t counter. The two branches MUST differ.
#if defined(NDEBUG)
    // (MinGW 8.1 ignores [[maybe_unused]] on data members; the member is
    // private and GCC never warns about unused private fields, so the
    // attribute is dropped to silence -Wattributes.)
    char m_inDispatchPadding = 0;   ///< release: empty, zero cost
#else
    std::size_t m_inDispatch = 0;                    ///< debug: dispatch-depth guard
#endif

    /// (Rev 6, P2-3) Every live CtTokenState created by makeTokenState is
    /// registered here (weak) so the destructor can flip alive=false + clear
    /// owner for ALL tokens while holding m_writeMutex (§9.2 契约 #1).
    /// unregisterHandler removes its own entry.
    std::vector<std::weak_ptr<detail::CtTokenState>> m_tokenStates;

    /// (P2 #8) Active batch staging state. m_batchTables is non-null once a
    /// batch has staged at least one write and is guarded by m_writeMutex.
    /// m_batchActive is written under m_writeMutex (beginBatch/endBatch) and
    /// read relaxed by isBatching() so status queries from any thread are
    /// data-race-free; it marks the beginBatch()..endBatch() window even
    /// before the first write. endBatch() publishes m_batchTables once.
    std::atomic<bool> m_batchActive{false};
    std::shared_ptr<detail::CtDispatchTables> m_batchTables;

    /// (Rev 3, N3) CtHandlerToken's destructor calls unregisterHandler(id)
    /// on the owning dispatcher base. The method is protected; the token is
    /// neither a derived class nor a member, so it MUST be a friend.
    friend class CtHandlerToken;

    /// (Rev 5, P1-3) CtEventLoop::exec calls dispatchAny (protected) during
    /// drain (§7.11 契约 #2). The loop is neither a derived class nor a
    /// member, so it MUST be a friend.
    friend class CtEventLoop;

    /// (Rev 12, P2-A) CtReceiver::unbindAll() calls unregisterReceiver
    /// (protected, §7.8). The receiver is neither a derived class nor a
    /// member, so it MUST be a friend.
    friend class CtReceiver;
};

/// RAII depth guard for the debug dispatch-depth counter (§9.2 契约 #3).
/// In release builds it is empty (zero cost); in debug it increments and
/// decrements m_inDispatch around send/broadcast.
#if defined(NDEBUG)
class CtInDispatchGuard {
public:
    CtInDispatchGuard() noexcept = default;
};
#else
class CtInDispatchGuard {
public:
    explicit CtInDispatchGuard(std::size_t& depth) noexcept : m_depth(&depth) {
        ++(*m_depth);
    }
    ~CtInDispatchGuard() noexcept { --(*m_depth); }

    CtInDispatchGuard(const CtInDispatchGuard&) = delete;
    CtInDispatchGuard& operator=(const CtInDispatchGuard&) = delete;

private:
    std::size_t* m_depth = nullptr;
};
#endif

/// Type-safe, event-set-bounded dispatcher.
///
/// EventSet is a CtEventSet<Ts...> (§7.4): all addHandler<T>/send<T> etc.
/// require T ∈ EventSet (static_assert). This is the ONLY public dispatcher
/// type applications use; CtDispatcherBase is an implementation detail.
template <typename EventSet>
class CtDispatcher : public CtDispatcherBase {
public:
    using event_set = EventSet;

    /// Register a handler for event type T on receiver.
    /// Requires: CtEventTraits<T>::kIsValid && EventSet::contains<T>.
    /// `receiver == nullptr` registers a BROADCAST entry (§8.2: delivered
    /// to all live receivers of type T). Returns a move-only RAII token.
    template <typename T>
    CtHandlerToken addHandler(const std::shared_ptr<CtReceiver>& receiver,
                              CtHandler<T> handler,
                              std::string_view name = {});

    /// Register a filter for event type T. Return true to intercept (event
    /// NOT delivered); false passes through. Filters run before handlers.
    template <typename T>
    CtHandlerToken addFilter(CtFilter<T> filter,
                             std::string_view name = {});

    /// Register a pure observer for event type T (const, read-only; runs
    /// both pre-dispatch and post-dispatch, see §8.1/§8.3).
    template <typename T>
    CtHandlerToken addObserver(CtObserver<T> observer,
                               std::string_view name = {});

    /// Synchronously dispatch `event` to a single receiver's handlers.
    /// Requires: T ∈ EventSet (static_assert) and the current thread OWNS
    /// both `receiver` and this dispatcher (dual thread-affinity assert,
    /// §8.1 Step 1). Zero heap allocations on the hot path (§11.1).
    template <typename T>
    CtDispatchResult send(const std::shared_ptr<CtReceiver>& receiver,
                          CtEvent<T>& event);

    /// Broadcast: deliver to ALL live receivers registered for T
    /// (publish-subscribe). Same thread-affinity assert base as send
    /// (dispatcher only, §8.2 Step 1).
    template <typename T>
    CtDispatchResult broadcast(CtEvent<T>& event);

    /// Queue `event` to be delivered on the receiver's affinity thread
    /// (async, §10). Full M2 semantics (§10.1): routes to the target
    /// thread's CtEventLoop queue via the erased pushAny boundary (one heap
    /// allocation for the holder). Returns kHandled if the event was
    /// ACCEPTED (queued), kUnhandled if no loop/queue exists for the target
    /// thread or the queue rejected it (overflow / cross-EventSet).
    /// NO trace phase recorded here (§7.8 契约 #8 — post may run on any
    /// thread; kQueued/kDropped are recorded by the affinity thread).
    template <typename T>
    CtDispatchResult post(const std::shared_ptr<CtReceiver>& receiver,
                          CtEvent<T>&& event);

    /// Queue `event` to an EXPLICIT target thread (async, §10). Same
    /// routing as post but bypasses the receiver's affinity — the pending
    /// record carries an EMPTY target (broadcast delivery, §8.2).
    template <typename T>
    CtDispatchResult postTo(CtThreadId targetThread,
                            CtEvent<T>&& event);

    /// Read the current trace snapshot (observability, §7.9).
    /// Hides CtDispatcherBase::trace() (non-const) — intended (§7.8 契约 #9).
    const CtTrace& trace() const noexcept { return m_trace; }

private:
    /// (Rev 7, P1-5 / M2) Concrete override of the base pure virtual: the
    /// drain path (§7.11 契约 #2). Runs the §8.1/§8.2 pipeline on the
    /// pending event — WITHOUT the sync-path thread assertion (drain runs
    /// on the queue's affinity thread == dispatcher's thread by setDispatcher
    /// contract, Rev 9 P2-4) and WITHOUT re-assigning the sequence (async
    /// events keep the queue-stamped enqueue order). Expired directed
    /// targets: kDropped in the dispatcher trace (§7.11 契约 #2 ③).
    void dispatchAny(CtPendingEventBase& pending) override;

    /// Run the observers for one phase (pre or post, §8.1 Step 4/7).
    template <typename T>
    void runObservers(const detail::CtDispatchView& view,
                      const CtEvent<T>& event, uint64_t receiverId);

    /// Run the filters; returns kFiltered on interception (or kNone to
    /// continue to handlers, §8.1 Step 5). Event is NON-const: filters may
    /// accept/ignore (audit WARN fix: a const param + const_cast was both
    /// redundant and a latent UB trap for a future const caller).
    template <typename T>
    CtDispatchResult runFilters(const detail::CtDispatchView& view,
                                CtEvent<T>& event, uint64_t receiverId);

    /// Deliver to one matching receiver's handler(s) (send, §8.1 Step 6).
    template <typename T>
    CtDispatchResult runDirectedHandlers(const detail::CtDispatchView& view,
                                         const std::shared_ptr<CtReceiver>& receiver,
                                         CtEvent<T>& event);

    /// Deliver to all live receivers + broadcast entries (broadcast, §8.2
    /// Step 6). Returns kHandled/kUnhandled/kNoReceiver.
    template <typename T>
    CtDispatchResult runBroadcastHandlers(const detail::CtDispatchView& view,
                                          CtEvent<T>& event);
};

} // namespace crisp::event

#include "ct_dispatcher.inl"
