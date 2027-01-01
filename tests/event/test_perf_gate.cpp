// Deterministic performance-regression gates for the sync dispatch hot path.
//
// Part of the CRISP event subsystem (crisp::event). CI must not gate on wall
// clock (docs/quality/03, docs/quality/04): timings vary with machine speed
// and load. These gates count machine-independent work instead:
//   - zero heap allocations per dispatch (shared operator-new counter)
//   - zero payload copies/moves per dispatch
//   - exact pipeline invocation and trace-record counts
//   - no COW table republication on the read-only dispatch path
// Any regression that adds a per-event copy, allocation or publish fails here
// deterministically on every machine.

#include "event/ct_dispatcher.h"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>

#include "test_harness.h"

// Shared allocation counter anchor defined once in test_allocation.cpp.
namespace test {
extern std::atomic<std::size_t> g_allocCount;
extern std::atomic<bool> g_counting;
} // namespace test

namespace {

std::atomic<int> g_payloadCopies{0};
std::atomic<int> g_payloadMoves{0};

/// Payload that counts every copy/move of itself.
struct CtPerfGatePayload {
    int value = 0;

    CtPerfGatePayload() = default;
    explicit CtPerfGatePayload(int v) : value(v) {}

    CtPerfGatePayload(const CtPerfGatePayload& other) : value(other.value) {
        g_payloadCopies.fetch_add(1, std::memory_order_relaxed);
    }
    CtPerfGatePayload(CtPerfGatePayload&& other) noexcept : value(other.value) {
        g_payloadMoves.fetch_add(1, std::memory_order_relaxed);
    }
    CtPerfGatePayload& operator=(const CtPerfGatePayload& other) {
        value = other.value;
        g_payloadCopies.fetch_add(1, std::memory_order_relaxed);
        return *this;
    }
    CtPerfGatePayload& operator=(CtPerfGatePayload&& other) noexcept {
        value = other.value;
        g_payloadMoves.fetch_add(1, std::memory_order_relaxed);
        return *this;
    }
};

} // namespace

CRISP_EVENT_TYPE(CtPerfGatePayload, "PerfGate");

namespace {

using namespace crisp::event;

using PerfGateSet = CtEventSet<CtPerfGatePayload>;
using PerfGateDispatcher = CtDispatcher<PerfGateSet>;

/// Exposes the protected snapshot() so a gate can assert no republication.
class CtSnapshotInspector : public PerfGateDispatcher {
public:
    std::shared_ptr<const detail::CtDispatchTables> tables() const {
        return snapshot();
    }
};

} // namespace

TEST_CASE(perf_gate_send_deterministic_work_budget)
{
    auto dispatcher = std::make_shared<CtSnapshotInspector>();
    auto receiver = createReceiver<CtReceiver>();

    int observerCalls = 0;
    int handlerCalls = 0;
    auto o = dispatcher->addObserver<CtPerfGatePayload>(
        [&](const CtEvent<CtPerfGatePayload>&, const CtDispatchContext&) {
            ++observerCalls;
        });
    auto f = dispatcher->addFilter<CtPerfGatePayload>(
        [](CtEvent<CtPerfGatePayload>&) { return false; });
    auto h = dispatcher->addHandler<CtPerfGatePayload>(
        receiver,
        [&](CtEvent<CtPerfGatePayload>& ev) { ++handlerCalls; ev.accept(); });

    // Warm up before arming: the TLS snapshot cache and trace ring must be
    // hot (same discipline as m1_hot_path_send_allocates_zero).
    {
        CtEvent<CtPerfGatePayload> warmEvent(CtPerfGatePayload{1});
        dispatcher->send(receiver, warmEvent);
    }
    dispatcher->CtDispatcherBase::trace().clear();
    const auto tablesBefore = dispatcher->tables();
    const std::uint64_t versionBefore = tablesBefore->version;
    const int handlerBefore = handlerCalls;
    const int observerBefore = observerCalls;

    CtEvent<CtPerfGatePayload> ev(CtPerfGatePayload{42});
    g_payloadCopies.store(0, std::memory_order_relaxed);
    g_payloadMoves.store(0, std::memory_order_relaxed);
    test::g_allocCount.store(0, std::memory_order_relaxed);
    test::g_counting.store(true, std::memory_order_relaxed);

    constexpr int kIters = 32;
    bool allHandled = true;
    for (int i = 0; i < kIters; ++i) {
        if (dispatcher->send(receiver, ev) != CtDispatchResult::kHandled)
            allHandled = false;
    }

    test::g_counting.store(false, std::memory_order_relaxed);
    EXPECT_TRUE(allHandled);
    EXPECT_EQ(test::g_allocCount.load(std::memory_order_relaxed), 0u);
    EXPECT_EQ(g_payloadCopies.load(std::memory_order_relaxed), 0);
    EXPECT_EQ(g_payloadMoves.load(std::memory_order_relaxed), 0);
    EXPECT_EQ(handlerCalls - handlerBefore, kIters);
    EXPECT_EQ(observerCalls - observerBefore, 2 * kIters);
    EXPECT_EQ(dispatcher->CtDispatcherBase::trace().count(),
              static_cast<std::size_t>(4 * kIters));
    EXPECT_TRUE(dispatcher->tables().get() == tablesBefore.get());
    EXPECT_EQ(dispatcher->tables()->version, versionBefore);
    (void)o;
    (void)f;
    (void)h;
}

TEST_CASE(perf_gate_broadcast_deterministic_work_budget)
{
    auto dispatcher = std::make_shared<CtSnapshotInspector>();
    auto receiverA = createReceiver<CtReceiver>();
    auto receiverB = createReceiver<CtReceiver>();

    int observerCalls = 0;
    int handlerCalls = 0;
    auto o = dispatcher->addObserver<CtPerfGatePayload>(
        [&](const CtEvent<CtPerfGatePayload>&, const CtDispatchContext&) {
            ++observerCalls;
        });
    auto f = dispatcher->addFilter<CtPerfGatePayload>(
        [](CtEvent<CtPerfGatePayload>&) { return false; });
    auto hA = dispatcher->addHandler<CtPerfGatePayload>(
        receiverA, [&](CtEvent<CtPerfGatePayload>&) { ++handlerCalls; });
    auto hB = dispatcher->addHandler<CtPerfGatePayload>(
        receiverB, [&](CtEvent<CtPerfGatePayload>&) { ++handlerCalls; });

    {
        CtEvent<CtPerfGatePayload> warmEvent(CtPerfGatePayload{1});
        dispatcher->broadcast(warmEvent);
    }
    dispatcher->CtDispatcherBase::trace().clear();
    const auto tablesBefore = dispatcher->tables();
    const std::uint64_t versionBefore = tablesBefore->version;
    const int handlerBefore = handlerCalls;
    const int observerBefore = observerCalls;

    CtEvent<CtPerfGatePayload> ev(CtPerfGatePayload{7});
    g_payloadCopies.store(0, std::memory_order_relaxed);
    g_payloadMoves.store(0, std::memory_order_relaxed);
    test::g_allocCount.store(0, std::memory_order_relaxed);
    test::g_counting.store(true, std::memory_order_relaxed);

    constexpr int kIters = 16;
    for (int i = 0; i < kIters; ++i)
        dispatcher->broadcast(ev);

    test::g_counting.store(false, std::memory_order_relaxed);
    EXPECT_EQ(test::g_allocCount.load(std::memory_order_relaxed), 0u);
    EXPECT_EQ(g_payloadCopies.load(std::memory_order_relaxed), 0);
    EXPECT_EQ(g_payloadMoves.load(std::memory_order_relaxed), 0);
    EXPECT_EQ(handlerCalls - handlerBefore, 2 * kIters);
    EXPECT_EQ(observerCalls - observerBefore, 2 * kIters);
    // 1 dispatched + 2 observer phases + 2 delivered handlers per broadcast.
    EXPECT_EQ(dispatcher->CtDispatcherBase::trace().count(),
              static_cast<std::size_t>(5 * kIters));
    EXPECT_TRUE(dispatcher->tables().get() == tablesBefore.get());
    EXPECT_EQ(dispatcher->tables()->version, versionBefore);
    (void)o;
    (void)f;
    (void)hA;
    (void)hB;
}
