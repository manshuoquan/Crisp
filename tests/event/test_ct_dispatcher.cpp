// Unit tests for CtDispatcher (M1 sync core).
//
// Part of the CRISP event subsystem (crisp::event). Covers sec. 13.1 contracts:
// COW snapshot consistency, weak_ptr skipping, token lifecycle, send
// thread-affinity assertion, filter ordering, first-accept stopping,
// broadcast OR semantics, observer pre/post phases, and trace phase
// sequences. Hand-written test doubles only (NO mock framework).
//
// The dispatcher MUST be heap-allocated via std::make_shared (sec. 7.8) --
// CtDispatcherBase::makeTokenState() calls shared_from_this(). Controlled test
// exception: placement-new into shared storage with a custom deleter still
// enables enable_shared_from_this while forcing deterministic address reuse.

#include "event/ct_dispatcher.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <new>
#include <string>
#include <thread>
#include <vector>

#include "test_harness.h"
#include "tu_a.h"
#include "tu_b.h"

namespace {
using namespace crisp::event;

struct MousePayload {
    int x = 0;
    int y = 0;
};

struct KeyPayload {
    int key = 0;
};

struct TimerPayload {
    int timerId = 0;
};

} // namespace (anonymous)

CRISP_EVENT_TYPE(MousePayload, "Mouse");
CRISP_EVENT_TYPE(KeyPayload, "Key");
CRISP_EVENT_TYPE(TimerPayload, "Timer");

namespace {
using namespace crisp::event;

using TestEventSet = CtEventSet<MousePayload, KeyPayload, TimerPayload>;
using TestDispatcher = CtDispatcher<TestEventSet>;

// --- helpers ---------------------------------------------------------------

class TestReceiver : public CtReceiver {
public:
    int mouseCalls = 0;
    int keyCalls = 0;
    int timerCalls = 0;
    bool acceptMouse = true;
};

std::shared_ptr<TestReceiver> makeReceiver() {
    return createReceiver<TestReceiver>();
}

// --- COW snapshot consistency (sec. 13.1 #3) -----------------------------------

TEST_CASE(m1_cow_snapshot_unregister_between_dispatches_takes_effect)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    auto receiver = makeReceiver();

    int calls = 0;
    auto token = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>&) { ++calls; });

    CtEvent<MousePayload> ev1(MousePayload{1, 1});
    dispatcher->send(receiver, ev1);
    EXPECT_EQ(calls, 1);

    token = CtHandlerToken{}; // destroy: unregister takes effect at next dispatch

    CtEvent<MousePayload> ev2(MousePayload{2, 2});
    dispatcher->send(receiver, ev2);
    EXPECT_EQ(calls, 1); // still 1: second dispatch found no handler
}

// --- weak_ptr skip (sec. 13.1 #4) ----------------------------------------------

TEST_CASE(m1_expired_receiver_is_skipped_not_called)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    int calls = 0;
    CtHandlerToken token;
    {
        auto receiver = makeReceiver();
        token = dispatcher->addHandler<MousePayload>(
            receiver, [&](CtEvent<MousePayload>&) { ++calls; });

        CtEvent<MousePayload> ev(MousePayload{0, 0});
        dispatcher->send(receiver, ev);
        EXPECT_EQ(calls, 1);
    } // receiver destroyed here; snapshot still holds its weak entry

    auto receiver2 = makeReceiver();
    CtEvent<MousePayload> ev2(MousePayload{0, 0});
    dispatcher->send(receiver2, ev2); // old weak entry: lock() fails, skipped
    EXPECT_EQ(calls, 1); // no call through the expired receiver
}

// --- token lifecycle (sec. 13.1 #5) --------------------------------------------

TEST_CASE(m1_token_move_only_and_destroy_unregisters)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    auto receiver = makeReceiver();

    int calls = 0;
    auto token = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>&) { ++calls; });
    EXPECT_TRUE(token.valid());

    CtHandlerToken moved = std::move(token);
    EXPECT_TRUE(moved.valid());
    EXPECT_TRUE(!token.valid()); // moved-from is null

    // Destroying the moved token unregisters.
    moved = CtHandlerToken{};
    CtEvent<MousePayload> ev(MousePayload{5, 5});
    dispatcher->send(receiver, ev);
    EXPECT_EQ(calls, 0);
}

TEST_CASE(m1_token_outliving_dispatcher_is_safe)
{
    int calls = 0;
    CtHandlerToken token;
    {
        auto dispatcher = std::make_shared<TestDispatcher>();
        auto receiver = makeReceiver();
        token = dispatcher->addHandler<MousePayload>(
            receiver, [&](CtEvent<MousePayload>&) { ++calls; });
    } // dispatcher destroyed; token must not dangle
    // Token destructor runs here -- must be a no-op (alive flipped false).
}

// --- send thread-affinity (sec. 13.1 #6) ---------------------------------------

TEST_CASE(m1_send_on_thread_returns_result)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    auto receiver = makeReceiver();

    int calls = 0;
    auto token = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>& ev) {
            ++calls;
            ev.accept();
        });

    CtEvent<MousePayload> ev(MousePayload{7, 7});
    const auto result = dispatcher->send(receiver, ev);
    EXPECT_EQ(static_cast<int>(result), static_cast<int>(CtDispatchResult::kHandled));
    EXPECT_EQ(calls, 1);
}

// --- filter ordering (sec. 13.1 #7) --------------------------------------------

TEST_CASE(m1_filters_run_in_registration_order)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    auto receiver = makeReceiver();

    std::vector<int> order;
    auto f1 = dispatcher->addFilter<MousePayload>([&](CtEvent<MousePayload>&) {
        order.push_back(1);
        return false;
    });
    auto f2 = dispatcher->addFilter<MousePayload>([&](CtEvent<MousePayload>&) {
        order.push_back(2);
        return false;
    });
    auto f3 = dispatcher->addFilter<MousePayload>([&](CtEvent<MousePayload>&) {
        order.push_back(3);
        return false;
    });

    CtEvent<MousePayload> ev(MousePayload{1, 2});
    dispatcher->send(receiver, ev);

    EXPECT_EQ(order.size(), static_cast<std::size_t>(3));
    if (order.size() == 3) {
        EXPECT_EQ(order[0], 1);
        EXPECT_EQ(order[1], 2);
        EXPECT_EQ(order[2], 3);
    }
}

// --- first accept stops (sec. 13.1 #8) -----------------------------------------

TEST_CASE(m1_first_accept_stops_later_handlers)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    auto receiver = makeReceiver();

    int firstCalls = 0;
    int secondCalls = 0;
    auto t1 = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>& ev) {
            ++firstCalls;
            ev.accept();
        });
    auto t2 = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>&) { ++secondCalls; });

    CtEvent<MousePayload> ev(MousePayload{1, 1});
    const auto result = dispatcher->send(receiver, ev);

    EXPECT_EQ(firstCalls, 1);
    EXPECT_EQ(secondCalls, 0); // first accept stopped delivery
    EXPECT_EQ(static_cast<int>(result), static_cast<int>(CtDispatchResult::kHandled));
}

// --- broadcast OR semantics (sec. 13.1 #9) -------------------------------------

TEST_CASE(m1_broadcast_all_receivers_called_accept_or)
{
    auto dispatcher = std::make_shared<TestDispatcher>();

    int accepted = 0;
    int ignored = 0;
    auto r1 = makeReceiver();
    auto r2 = makeReceiver();
    auto t1 = dispatcher->addHandler<MousePayload>(r1, [&](CtEvent<MousePayload>& ev) {
        ++accepted;
        ev.accept();
    });
    auto t2 = dispatcher->addHandler<MousePayload>(r2, [&](CtEvent<MousePayload>&) { ++ignored; });

    CtEvent<MousePayload> ev(MousePayload{2, 3});
    const auto result = dispatcher->broadcast(ev);

    EXPECT_EQ(accepted, 1);
    EXPECT_EQ(ignored, 1); // broadcast delivers to ALL, even after accept
    EXPECT_EQ(static_cast<int>(result), static_cast<int>(CtDispatchResult::kHandled));
}

TEST_CASE(m1_broadcast_all_ignore_returns_unhandled)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    auto r1 = makeReceiver();
    auto r2 = makeReceiver();
    auto t1 = dispatcher->addHandler<MousePayload>(r1, [&](CtEvent<MousePayload>&) {});
    auto t2 = dispatcher->addHandler<MousePayload>(r2, [&](CtEvent<MousePayload>&) {});

    CtEvent<MousePayload> ev(MousePayload{1, 1});
    const auto result = dispatcher->broadcast(ev);
    EXPECT_EQ(static_cast<int>(result), static_cast<int>(CtDispatchResult::kUnhandled));
}

TEST_CASE(m1_broadcast_no_receiver_returns_kNoReceiver)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    CtEvent<MousePayload> ev(MousePayload{1, 1});
    const auto result = dispatcher->broadcast(ev);
    EXPECT_EQ(static_cast<int>(result), static_cast<int>(CtDispatchResult::kNoReceiver));
}

// --- observer pre/post (sec. 13.1 #10) -----------------------------------------

TEST_CASE(m1_observer_pre_post_phases)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    auto receiver = makeReceiver();

    std::vector<CtTracePhase> phases;
    auto t = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>& ev) { ev.accept(); });
    auto o = dispatcher->addObserver<MousePayload>(
        [&](const CtEvent<MousePayload>&, const CtDispatchContext& ctx) {
            phases.push_back(ctx.phase());
        });

    dispatcher->CtDispatcherBase::trace().clear();
    CtEvent<MousePayload> ev(MousePayload{4, 5});
    dispatcher->send(receiver, ev);

    // Pre and post observer callbacks: 2 entries, both kObserved.
    EXPECT_EQ(phases.size(), static_cast<std::size_t>(2));
    if (phases.size() == 2) {
        EXPECT_EQ(static_cast<int>(phases[0]), static_cast<int>(CtTracePhase::kObserved));
        EXPECT_EQ(static_cast<int>(phases[1]), static_cast<int>(CtTracePhase::kObserved));
    }
}

// --- trace phases (sec. 13.1 #11) ---------------------------------------------

TEST_CASE(m1_trace_phase_sequence_full_send)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    auto receiver = makeReceiver();

    auto t = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>& ev) { ev.accept(); });
    // sec. 13.1 #11 expects the full kDispatched/kObserved/kDelivered/kObserved
    // sequence -- the two kObserved records come from a registered observer.
    auto o = dispatcher->addObserver<MousePayload>(
        [&](const CtEvent<MousePayload>&, const CtDispatchContext&) {});

    dispatcher->CtDispatcherBase::trace().clear();
    CtEvent<MousePayload> ev(MousePayload{9, 9});
    dispatcher->send(receiver, ev);

    const auto& trace = dispatcher->trace();
    const auto n = trace.count();
    EXPECT_TRUE(n >= 4);
    if (n >= 4) {
        EXPECT_EQ(static_cast<int>(trace.at(n - 4).phase), static_cast<int>(CtTracePhase::kDispatched));
        EXPECT_EQ(static_cast<int>(trace.at(n - 3).phase), static_cast<int>(CtTracePhase::kObserved));
        EXPECT_EQ(static_cast<int>(trace.at(n - 2).phase), static_cast<int>(CtTracePhase::kDelivered));
        EXPECT_EQ(static_cast<int>(trace.at(n - 1).phase), static_cast<int>(CtTracePhase::kObserved));
    }
}

TEST_CASE(m1_trace_phase_sequence_filtered)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    auto receiver = makeReceiver();

    auto f = dispatcher->addFilter<MousePayload>([](CtEvent<MousePayload>&) { return true; });
    auto t = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>& ev) { ev.accept(); });

    dispatcher->CtDispatcherBase::trace().clear();
    CtEvent<MousePayload> ev(MousePayload{1, 2});
    const auto result = dispatcher->send(receiver, ev);

    EXPECT_EQ(static_cast<int>(result), static_cast<int>(CtDispatchResult::kFiltered));
    const auto& trace = dispatcher->trace();
    const auto n = trace.count();
    EXPECT_TRUE(n >= 2);
    if (n >= 2) {
        EXPECT_EQ(static_cast<int>(trace.at(n - 2).phase), static_cast<int>(CtTracePhase::kDispatched));
        EXPECT_EQ(static_cast<int>(trace.at(n - 1).phase), static_cast<int>(CtTracePhase::kFiltered));
    }
    // No post-observer, no kDelivered (interception short-circuits, sec. 8.3 #3).
}

// --- cross-TU key stability (sec. 13.2) ----------------------------------------

TEST_CASE(m1_cross_tu_type_key_stable)
{
    EXPECT_EQ(tu_a::sharedKey(), tu_b::sharedKey());
    EXPECT_NE(tu_a::sharedKey(), tu_a::uniqueKey());
    EXPECT_NE(tu_a::sharedKey(), tu_b::uniqueKey());
    EXPECT_NE(tu_a::uniqueKey(), tu_b::uniqueKey());
}

// --- COW mid-dispatch mutation (04 sec. 13.1 #3 / docs 08 sec. 1.1 G3) --------------
// Registering/unregistering DURING dispatch must not change the snapshot the
// current dispatch is walking (docs 08: flat tables are per-snapshot values).

TEST_CASE(m1_cow_mutation_during_dispatch_keeps_current_view)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    auto receiver = makeReceiver();

    int firstCalls = 0;
    int secondCalls = 0;
    CtHandlerToken second;
    // Two handlers on the same event type; the FIRST unregisters the SECOND
    // while the current dispatch is in flight. Registration order = id order.
    auto first = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>&) {
            ++firstCalls;
            second = CtHandlerToken{}; // unregister mid-dispatch
        });
    second = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>&) { ++secondCalls; });
    (void)first; // keep the first token alive for the whole case

    CtEvent<MousePayload> ev1(MousePayload{1, 1});
    dispatcher->send(receiver, ev1);
    // Current dispatch used the pre-mutation snapshot: BOTH handlers ran.
    EXPECT_EQ(firstCalls, 1);
    EXPECT_EQ(secondCalls, 1);

    CtEvent<MousePayload> ev2(MousePayload{2, 2});
    dispatcher->send(receiver, ev2);
    // Next dispatch sees the published (post-mutation) snapshot: only first.
    EXPECT_EQ(firstCalls, 2);
    EXPECT_EQ(secondCalls, 1);
}

// --- owned registration name (P1: no dangling std::string_view) ------------

class NameInspectorDispatcher : public TestDispatcher {
public:
    std::shared_ptr<const detail::CtDispatchTables> tables() const {
        return snapshot();
    }
    void unregisterReceiverForTest(uint64_t receiverObjectId) {
        unregisterReceiver(receiverObjectId);
    }
};

TEST_CASE(m1_registration_name_owned_after_temporary_destroyed)
{
    auto dispatcher = std::make_shared<NameInspectorDispatcher>();
    auto receiver = makeReceiver();
    const uint64_t key = CtTypeKey<MousePayload>::value();

    // Heap-backed (>15 bytes, beyond SSO) temporary std::strings passed as
    // string_view to every add* path: with the old std::string_view member the
    // freed heap buffer would dangle once the statement ended. The owned
    // std::string copy must keep the names valid.
    const std::string handlerName = "handler_tmp_" + std::string(48, 'x');
    const std::string filterName = "filter_tmp_" + std::string(48, 'y');
    const std::string observerName = "observer_tmp_" + std::string(48, 'z');

    auto h = dispatcher->addHandler<MousePayload>(
        receiver, [](CtEvent<MousePayload>&) {}, std::string(handlerName));
    auto f = dispatcher->addFilter<MousePayload>(
        [](CtEvent<MousePayload>&) { return false; },
        std::string(filterName));
    auto o = dispatcher->addObserver<MousePayload>(
        [](const CtEvent<MousePayload>&, const CtDispatchContext&) {},
        std::string(observerName));

    const auto tables = dispatcher->tables();
    const auto* handlers = tables->handlers.find(key);
    const auto* filters = tables->filters.find(key);
    const auto* observers = tables->observers.find(key);
    EXPECT_TRUE(handlers != nullptr && !handlers->empty());
    EXPECT_TRUE(filters != nullptr && !filters->empty());
    EXPECT_TRUE(observers != nullptr && !observers->empty());
    if (handlers && !handlers->empty())
        EXPECT_EQ(handlers->back().name, handlerName);
    if (filters && !filters->empty())
        EXPECT_EQ(filters->back().name, filterName);
    if (observers && !observers->empty())
        EXPECT_EQ(observers->back().name, observerName);

    (void)h;
    (void)f;
    (void)o;
}

// --- batch publish (P2 #8): O(N) COW + 1 publish ---------------------------

TEST_CASE(p2_batch_single_version_bump_for_many_registrations)
{
    auto dispatcher = std::make_shared<NameInspectorDispatcher>();
    auto receiver = makeReceiver();
    const uint64_t initialVersion = dispatcher->tables()->version;

    // Without batching, each add* publishes once (N version bumps).
    std::vector<CtHandlerToken> single;
    for (int i = 0; i < 4; ++i)
        single.push_back(dispatcher->addHandler<MousePayload>(
            receiver, [](CtEvent<MousePayload>&) {}));
    const uint64_t afterSingle = dispatcher->tables()->version;
    EXPECT_EQ(afterSingle - initialVersion, 4u);
    single.clear();

    // With batching, N add* publish once at endBatch() (1 version bump).
    const uint64_t beforeBatch = dispatcher->tables()->version;
    std::vector<CtHandlerToken> batched;
    dispatcher->beginBatch();
    EXPECT_TRUE(dispatcher->isBatching());
    for (int i = 0; i < 16; ++i)
        batched.push_back(dispatcher->addHandler<MousePayload>(
            receiver, [](CtEvent<MousePayload>&) {}));
    EXPECT_EQ(dispatcher->tables()->version, beforeBatch); // not published yet
    dispatcher->endBatch();
    EXPECT_FALSE(dispatcher->isBatching());
    EXPECT_EQ(dispatcher->tables()->version - beforeBatch, 1u);

    const auto* handlers =
        dispatcher->tables()->handlers.find(CtTypeKey<MousePayload>::value());
    EXPECT_TRUE(handlers != nullptr);
    if (handlers)
        EXPECT_EQ(handlers->size(), 16u);
}

TEST_CASE(p2_batch_changes_invisible_until_end_batch)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    auto receiver = makeReceiver();
    int calls = 0;

    dispatcher->beginBatch();
    auto token = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>&) { ++calls; });

    CtEvent<MousePayload> before(MousePayload{1, 0});
    dispatcher->send(receiver, before);
    EXPECT_EQ(calls, 0); // staged: invisible to dispatch until endBatch()

    dispatcher->endBatch();
    dispatcher->send(receiver, before);
    EXPECT_EQ(calls, 1); // now visible

    (void)token;
}

TEST_CASE(p2_batch_unregister_during_batch_is_staged)
{
    auto dispatcher = std::make_shared<NameInspectorDispatcher>();
    auto receiver = makeReceiver();
    int calls = 0;

    dispatcher->beginBatch();
    auto t1 = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>&) { ++calls; });
    auto t2 = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>&) { ++calls; });
    t1 = CtHandlerToken{}; // unregister inside batch: staged, not published
    dispatcher->endBatch();

    const auto* handlers =
        dispatcher->tables()->handlers.find(CtTypeKey<MousePayload>::value());
    EXPECT_TRUE(handlers != nullptr);
    if (handlers)
        EXPECT_EQ(handlers->size(), 1u);

    CtEvent<MousePayload> ev(MousePayload{2, 0});
    dispatcher->send(receiver, ev);
    EXPECT_EQ(calls, 1); // only t2 fires

    (void)t2;
}

TEST_CASE(p2_batch_unmatched_end_batch_is_noop)
{
    auto dispatcher = std::make_shared<NameInspectorDispatcher>();
    const uint64_t before = dispatcher->tables()->version;
    dispatcher->endBatch(); // no active batch
    EXPECT_EQ(dispatcher->tables()->version, before);
    EXPECT_FALSE(dispatcher->isBatching());
}

TEST_CASE(p2_batch_empty_batch_does_not_publish)
{
    auto dispatcher = std::make_shared<NameInspectorDispatcher>();
    const uint64_t before = dispatcher->tables()->version;
    dispatcher->beginBatch();
    EXPECT_TRUE(dispatcher->isBatching());
    dispatcher->endBatch(); // no writes: m_batchTables stays null
    EXPECT_FALSE(dispatcher->isBatching());
    EXPECT_EQ(dispatcher->tables()->version, before);
}

TEST_CASE(p2_batch_unmatched_unregister_does_not_publish)
{
    auto dispatcher = std::make_shared<NameInspectorDispatcher>();
    auto receiver = makeReceiver();
    auto token = dispatcher->addHandler<MousePayload>(
        receiver, [](CtEvent<MousePayload>&) {});
    const uint64_t before = dispatcher->tables()->version;

    dispatcher->beginBatch();
    // No entry matches this receiver id: staging snapshot created by
    // writableTablesLocked() must be discarded, not published at endBatch().
    dispatcher->unregisterReceiverForTest(receiver->objectId() + 1000u);
    dispatcher->endBatch();
    EXPECT_EQ(dispatcher->tables()->version, before);

    const auto* handlers =
        dispatcher->tables()->handlers.find(CtTypeKey<MousePayload>::value());
    EXPECT_TRUE(handlers != nullptr);
    if (handlers)
        EXPECT_EQ(handlers->size(), 1u);
    (void)token;
}

TEST_CASE(p2_batch_dispatcher_destroyed_while_batch_active)
{
    auto dispatcher = std::make_shared<NameInspectorDispatcher>();
    auto receiver = makeReceiver();
    dispatcher->beginBatch();
    EXPECT_TRUE(dispatcher->isBatching());
    auto token = dispatcher->addHandler<MousePayload>(
        receiver, [](CtEvent<MousePayload>&) {});
    // Dispatcher destructor flips token alive=false under m_writeMutex;
    // no endBatch() called. Verifies no assert / no crash / no orphan publish.
    dispatcher.reset();
    token = CtHandlerToken{};
}

// --- version-validated snapshot cache (P2 #7) -------------------------------

TEST_CASE(p2_snapshot_cache_tracks_published_version)
{
    auto dispatcher = std::make_shared<NameInspectorDispatcher>();
    auto receiver = makeReceiver();
    auto first = dispatcher->tables();
    EXPECT_EQ(dispatcher->tables().get(), first.get()); // cache hit: same tables
    const uint64_t v0 = first->version;

    auto token = dispatcher->addHandler<MousePayload>(
        receiver, [](CtEvent<MousePayload>&) {});
    auto after = dispatcher->tables();
    EXPECT_TRUE(after.get() != first.get()); // new COW snapshot published
    EXPECT_EQ(after->version, v0 + 1u);
    EXPECT_EQ(dispatcher->tables().get(), after.get()); // cache refreshed
    (void)token;
}

TEST_CASE(p2_snapshot_cache_isolated_per_dispatcher)
{
    auto d1 = std::make_shared<NameInspectorDispatcher>();
    auto d2 = std::make_shared<NameInspectorDispatcher>();
    auto receiver = makeReceiver();
    auto t1 = d1->addHandler<MousePayload>(
        receiver, [](CtEvent<MousePayload>&) {});
    auto t2 = d2->addHandler<MousePayload>(
        receiver, [](CtEvent<MousePayload>&) {});
    auto t3 = d2->addHandler<MousePayload>(
        receiver, [](CtEvent<MousePayload>&) {});
    // Different versions (d1=1, d2=2) plus pointer identity so a cache keyed
    // only on version (ignoring owner) cannot pass by aliasing the two tables.
    EXPECT_EQ(d1->tables()->version, 1u);
    EXPECT_EQ(d2->tables()->version, 2u);
    const auto* p1 = d1->tables().get();
    const auto* p2 = d2->tables().get();
    EXPECT_TRUE(p1 != p2);

    // Interleaved reads on one thread must not confuse owner/version.
    EXPECT_EQ(d1->tables().get(), p1);
    EXPECT_EQ(d2->tables().get(), p2);
    EXPECT_EQ(d1->tables().get(), p1);
    (void)t1;
    (void)t2;
    (void)t3;
}

TEST_CASE(p2_snapshot_cache_concurrent_publish_and_read)
{
    auto dispatcher = std::make_shared<NameInspectorDispatcher>();
    auto receiver = makeReceiver();
    std::atomic<int> violations{0};
    std::atomic<int> ready{0};
    std::atomic<int> observedChanges{0};
    std::atomic<bool> start{false};
    std::atomic<bool> done{false};
    constexpr int kPublishes = 300;
    constexpr int kMaxReaderIterations = 200000;
    const uint64_t key = CtTypeKey<MousePayload>::value();

    std::vector<std::thread> readers;
    for (int i = 0; i < 2; ++i) {
        readers.emplace_back([&] {
            uint64_t last = 0;
            int changes = 0;
            ready.fetch_add(1, std::memory_order_release);
            while (!start.load(std::memory_order_acquire))
                std::this_thread::yield();
            for (int n = 0; n < kMaxReaderIterations; ++n) {
                auto snap = dispatcher->tables();
                // Monotonic version and coherent handler count (each
                // publish adds exactly one MousePayload handler).
                const auto* vec = snap->handlers.find(key);
                const std::size_t count = vec ? vec->size() : 0u;
                if (snap->version < last || count != snap->version)
                    violations.fetch_add(1, std::memory_order_relaxed);
                if (snap->version > last) {
                    last = snap->version;
                    ++changes;
                }
                if (done.load(std::memory_order_acquire) && changes > 0)
                    break;
            }
            observedChanges.fetch_add(changes, std::memory_order_relaxed);
        });
    }

    while (ready.load(std::memory_order_acquire) < 2)
        std::this_thread::yield();
    start.store(true, std::memory_order_release);
    std::vector<CtHandlerToken> tokens;
    for (int i = 0; i < kPublishes; ++i)
        tokens.push_back(dispatcher->addHandler<MousePayload>(
            receiver, [](CtEvent<MousePayload>&) {}));
    done.store(true, std::memory_order_release);
    for (auto& th : readers)
        th.join();

    EXPECT_EQ(violations.load(), 0);
    EXPECT_TRUE(observedChanges.load() > 0); // real publish/read overlap
    EXPECT_EQ(dispatcher->tables()->version, static_cast<uint64_t>(kPublishes));
}

// --- ABA safety of the TLS cache owner key (P2 #7 audit MUST) --------------

TEST_CASE(p2_snapshot_cache_aba_safe_across_dispatcher_recreation)
{
    auto receiver = makeReceiver();
    std::vector<std::shared_ptr<const detail::CtDispatchTables>> seen;
    std::vector<std::uintptr_t> addresses;
    // Destroy and recreate dispatchers on one thread at the SAME address so
    // the ABA window (recreated dispatcher at the same address and version 1)
    // is deterministic under every allocator, including ASan quarantine.
    // Even then the process-unique m_dispatcherId must force a cache miss.
    alignas(NameInspectorDispatcher)
        unsigned char storage[sizeof(NameInspectorDispatcher)];
    for (int i = 0; i < 32; ++i) {
        // shared_ptr(raw, deleter) initializes enable_shared_from_this just
        // like make_shared does. The deleter only runs the destructor because
        // the storage is this stack buffer, not an operator-new allocation.
        NameInspectorDispatcher* raw =
            ::new (static_cast<void*>(storage)) NameInspectorDispatcher();
        std::shared_ptr<NameInspectorDispatcher> d(
            raw, [](NameInspectorDispatcher* p) { p->~NameInspectorDispatcher(); });
        // Address identity only (no dereference); record the integer value
        // before d.reset() ends the object lifetime.
        addresses.push_back(reinterpret_cast<std::uintptr_t>(raw));
        auto token = d->addHandler<MousePayload>(
            receiver, [](CtEvent<MousePayload>&) {});
        auto snap = d->tables();
        EXPECT_EQ(snap->version, 1u);
        seen.push_back(snap);
        // The storage is reused next iteration: only the shared_ptr must own
        // the object at this point (token states hold weak references).
        EXPECT_EQ(d.use_count(), 1L);
        d.reset();
        token = CtHandlerToken{};
    }
    bool addressReused = false;
    for (std::size_t i = 0; i < addresses.size() && !addressReused; ++i)
        for (std::size_t j = 0; j < i; ++j)
            if (addresses[i] == addresses[j])
                addressReused = true;
    EXPECT_TRUE(addressReused); // ensures the ABA scenario actually occurred
    for (std::size_t i = 0; i < seen.size(); ++i)
        for (std::size_t j = 0; j < i; ++j)
            EXPECT_TRUE(seen[i].get() != seen[j].get());
}

// --- single-thread dispatch view: combined pipeline (P2 #9) ---------------

TEST_CASE(p2_single_thread_view_combined_pipeline)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    auto receiver = makeReceiver();

    int observed = 0, handlers = 0, filters = 0;
    std::vector<std::size_t> observedHandlerCounts;
    auto o = dispatcher->addObserver<MousePayload>(
        [&](const CtEvent<MousePayload>&, const CtDispatchContext& ctx) {
            if (ctx.phase() == CtTracePhase::kObserved) {
                ++observed;
                observedHandlerCounts.push_back(ctx.handlerCount());
            }
        });
    auto f = dispatcher->addFilter<MousePayload>(
        [&](CtEvent<MousePayload>&) { ++filters; return false; });
    auto h = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>&) { ++handlers; });
    // A second type with a handler only (null observer/filter view entries).
    auto h2 = dispatcher->addHandler<KeyPayload>(
        receiver, [](CtEvent<KeyPayload>&) {});

    dispatcher->CtDispatcherBase::trace().clear();
    CtEvent<MousePayload> ev(MousePayload{1, 2});
    const CtDispatchResult r = dispatcher->send(receiver, ev);

    // Pre + post observers (2), one filter, one directed handler.
    EXPECT_EQ(observed, 2);
    EXPECT_EQ(filters, 1);
    EXPECT_EQ(handlers, 1);
    EXPECT_EQ(observedHandlerCounts.size(), static_cast<std::size_t>(2));
    for (std::size_t count : observedHandlerCounts)
        EXPECT_EQ(count, static_cast<std::size_t>(1));
    EXPECT_EQ(r, CtDispatchResult::kUnhandled); // handler did not accept
    EXPECT_EQ(dispatcher->CtDispatcherBase::trace().count(), 4u);
    (void)o;
    (void)f;
    (void)h;
    (void)h2;
}

TEST_CASE(p2_single_thread_view_broadcast_pipeline)
{
    auto dispatcher = std::make_shared<TestDispatcher>();
    auto receiver = makeReceiver();

    int observed = 0, handlers = 0, filters = 0;
    std::vector<std::size_t> observedHandlerCounts;
    auto o = dispatcher->addObserver<MousePayload>(
        [&](const CtEvent<MousePayload>&, const CtDispatchContext& ctx) {
            ++observed;
            observedHandlerCounts.push_back(ctx.handlerCount());
        });
    auto f = dispatcher->addFilter<MousePayload>(
        [&](CtEvent<MousePayload>&) { ++filters; return false; });
    auto h = dispatcher->addHandler<MousePayload>(
        receiver, [&](CtEvent<MousePayload>& ev) { ++handlers; ev.accept(); });

    dispatcher->CtDispatcherBase::trace().clear();
    CtEvent<MousePayload> ev(MousePayload{3, 4});
    const CtDispatchResult r = dispatcher->broadcast(ev);

    EXPECT_EQ(observed, 2);
    EXPECT_EQ(filters, 1);
    EXPECT_EQ(handlers, 1);
    for (std::size_t count : observedHandlerCounts)
        EXPECT_EQ(count, static_cast<std::size_t>(1));
    EXPECT_EQ(r, CtDispatchResult::kHandled);
    EXPECT_EQ(dispatcher->CtDispatcherBase::trace().count(), 4u);
    (void)o;
    (void)f;
    (void)h;
}

} // namespace
