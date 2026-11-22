// MT4 work-stealing tests: batch detach, local queues, stealing, wakeup,
// cancellation, shutdown drain, and deterministic perf comparison.
// Hand-written test doubles, no mock framework (project rule).

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <utility>
#include <vector>

#include "thread/ct_thread_pool.h"
#include "test_harness.h"

using crisp::thread::CtSchedulingPolicy;
using crisp::thread::CtSchedulingStats;
using crisp::thread::CtTaskHandle;
using crisp::thread::CtTaskPhase;
using crisp::thread::CtThreadPool;

namespace {

/// Spin until a condition holds or a bounded deadline expires.
template <typename Pred>
bool waitUntil(Pred pred, std::chrono::milliseconds timeout =
                              std::chrono::milliseconds(5000)) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!pred()) {
        if (std::chrono::steady_clock::now() >= deadline)
            return false;
        std::this_thread::yield();
    }
    return true;
}

/// A task that blocks on an externally controlled flag.
CtTaskHandle<int> submitGate(CtThreadPool& pool, std::atomic<bool>& flag,
                             std::uint64_t priority = 100) {
    return pool.submit<int>(
        [&flag] {
            while (!flag.load(std::memory_order_acquire))
                std::this_thread::yield();
            return 0;
        },
        priority);
}

CtSchedulingStats statsOf(const CtThreadPool& pool) {
    CtSchedulingStats stats{};
    pool.copySchedulingStats(&stats);
    return stats;
}

} // namespace

TEST_CASE(ws_single_worker_priority_preserved) {
    CtThreadPool pool;
    pool.start(1, CtSchedulingPolicy::kWorkStealing);
    std::atomic<bool> release{false};
    auto barrier = submitGate(pool, release);

    std::atomic<int> first{0}, second{0};
    std::atomic<int> order{0};
    auto low = pool.submit<int>([&] { first.store(order.fetch_add(1)); return 1; }, 0);
    auto high = pool.submit<int>([&] { second.store(order.fetch_add(1)); return 2; }, 100);
    release.store(true);
    EXPECT_TRUE(barrier.waitForDone(5000));
    EXPECT_TRUE(low.waitForDone(5000));
    EXPECT_TRUE(high.waitForDone(5000));
    EXPECT_EQ(second.load(), 0);
    EXPECT_EQ(first.load(), 1);
    pool.shutdown();
}

TEST_CASE(ws_batch_reduces_global_pop_calls) {
    CtThreadPool pool;
    pool.start(1, CtSchedulingPolicy::kWorkStealing);
    std::atomic<bool> release{false};
    auto barrier = submitGate(pool, release);
    EXPECT_TRUE(waitUntil([&] { return barrier.phase() == CtTaskPhase::kRunning; }));

    constexpr int kTasks = 64;
    std::vector<CtTaskHandle<int>> handles;
    handles.reserve(kTasks);
    for (int i = 0; i < kTasks; ++i)
        handles.push_back(pool.submit<int>([i] { return i; }));

    release.store(true);
    for (auto& h : handles)
        EXPECT_TRUE(h.waitForDone(5000));
    const auto st = statsOf(pool);
    EXPECT_EQ(st.globalTasksTaken, static_cast<std::uint64_t>(kTasks + 1));
    EXPECT_LE(st.globalPopCalls, static_cast<std::uint64_t>(kTasks / 4));
    EXPECT_GE(st.localPops, static_cast<std::uint64_t>(kTasks));
    pool.shutdown();
}

TEST_CASE(ws_idle_worker_steals_tail) {
    CtThreadPool pool;
    pool.start(2, CtSchedulingPolicy::kWorkStealing);
    std::atomic<bool> gate1{false}, gate2{false};
    auto g1 = submitGate(pool, gate1);
    EXPECT_TRUE(waitUntil([&] { return g1.phase() == CtTaskPhase::kRunning; }));
    auto g2 = submitGate(pool, gate2);
    EXPECT_TRUE(waitUntil([&] { return g2.phase() == CtTaskPhase::kRunning; }));

    std::atomic<bool> anchorRunning{false};
    std::atomic<bool> sawSteal{false};
    auto anchor = pool.submit<int>(
        [&] {
            anchorRunning.store(true);
            sawSteal.store(waitUntil(
                [&] { return statsOf(pool).steals > 0; },
                std::chrono::milliseconds(4000)));
            return 99;
        },
        10);
    std::vector<CtTaskHandle<int>> lows;
    for (int i = 0; i < 4; ++i)
        lows.push_back(pool.submit<int>([i] { return i; }, 0));

    gate1.store(true);
    EXPECT_TRUE(waitUntil([&] { return anchorRunning.load(); }));
    gate2.store(true);

    EXPECT_TRUE(anchor.waitForDone(5000));
    for (auto& h : lows)
        EXPECT_TRUE(h.waitForDone(5000));
    EXPECT_TRUE(statsOf(pool).steals > 0u);
    EXPECT_TRUE(statsOf(pool).localPops > 0u);
    EXPECT_EQ(std::get<int>(anchor.result()), 99);
    EXPECT_TRUE(sawSteal.load());
    pool.shutdown();
}

TEST_CASE(ws_parked_worker_wakes_on_work_arrival) {
    CtThreadPool pool;
    pool.start(2, CtSchedulingPolicy::kWorkStealing);
    std::atomic<bool> gate{false}, holdB{false};
    auto g = submitGate(pool, gate);
    EXPECT_TRUE(waitUntil([&] { return g.phase() == CtTaskPhase::kRunning; }));
    const bool sawParked =
        waitUntil([&] { return statsOf(pool).idleParked >= 1; });
    EXPECT_TRUE(sawParked);

    // Hold B after it wakes so all later tasks are queued before it refills.
    auto bHold = submitGate(pool, holdB, 200);
    EXPECT_TRUE(waitUntil([&] { return bHold.phase() == CtTaskPhase::kRunning; }));

    std::atomic<bool> sawSteal{false};
    auto blocker = pool.submit<int>(
        [&] {
            sawSteal.store(waitUntil([&] { return statsOf(pool).steals > 0; },
                                     std::chrono::milliseconds(4000)));
            return 100;
        },
        10);
    std::vector<CtTaskHandle<int>> handles;
    handles.push_back(std::move(blocker));
    for (int i = 0; i < 4; ++i)
        handles.push_back(pool.submit<int>([i] { return i; }));
    const auto expectedTaken = static_cast<std::uint64_t>(7);
    holdB.store(true);
    EXPECT_TRUE(waitUntil([&] {
        return statsOf(pool).globalTasksTaken >= expectedTaken &&
               handles.front().phase() == CtTaskPhase::kRunning;
    }));

    gate.store(true);
    for (auto& h : handles)
        EXPECT_TRUE(h.waitForDone(5000));
    EXPECT_TRUE(sawSteal.load());
    EXPECT_TRUE(statsOf(pool).steals > 0u);
    EXPECT_TRUE(bHold.waitForDone(5000));
    EXPECT_TRUE(g.waitForDone(5000));
    pool.shutdown();
}

TEST_CASE(ws_cancel_task_in_local_queue) {
    CtThreadPool pool;
    pool.start(2, CtSchedulingPolicy::kWorkStealing);
    std::atomic<bool> gate1{false}, gate2{false};
    auto g1 = submitGate(pool, gate1);
    EXPECT_TRUE(waitUntil([&] { return g1.phase() == CtTaskPhase::kRunning; }));
    auto g2 = submitGate(pool, gate2);
    EXPECT_TRUE(waitUntil([&] { return g2.phase() == CtTaskPhase::kRunning; }));

    std::atomic<bool> ran{false};
    std::atomic<bool> cancelDone{false};
    auto anchor = pool.submit<int>(
        [&] {
            while (!cancelDone.load(std::memory_order_acquire))
                std::this_thread::yield();
            return 1;
        },
        10);
    auto victim = pool.submit<int>([&] { ran.store(true); return 2; }, 0);

    gate1.store(true);
    EXPECT_TRUE(waitUntil([&] { return anchor.phase() == CtTaskPhase::kRunning; }));
    victim.cancel();
    cancelDone.store(true, std::memory_order_release);
    gate2.store(true);
    EXPECT_TRUE(anchor.waitForDone(5000));
    EXPECT_EQ(victim.phase(), CtTaskPhase::kCancelled);
    EXPECT_FALSE(ran.load());
    pool.shutdown();
}

TEST_CASE(ws_shutdown_drains_local_queues) {
    CtThreadPool pool;
    pool.start(2, CtSchedulingPolicy::kWorkStealing);
    std::atomic<bool> gate1{false}, gate2{false};
    auto g1 = submitGate(pool, gate1);
    EXPECT_TRUE(waitUntil([&] { return g1.phase() == CtTaskPhase::kRunning; }));
    auto g2 = submitGate(pool, gate2);
    EXPECT_TRUE(waitUntil([&] { return g2.phase() == CtTaskPhase::kRunning; }));

    std::atomic<int> done{0};
    std::vector<CtTaskHandle<int>> handles;
    for (int i = 0; i < 8; ++i)
        handles.push_back(pool.submit<int>([&] { done.fetch_add(1); return 1; }));
    gate1.store(true);
    gate2.store(true);
    pool.shutdown();
    EXPECT_EQ(done.load(), 8);
    for (auto& h : handles)
        EXPECT_TRUE(h.isDone());
}

TEST_CASE(ws_shared_policy_has_no_steal) {
    CtThreadPool pool;
    pool.start(2, CtSchedulingPolicy::kSharedQueue);
    std::vector<CtTaskHandle<int>> handles;
    for (int i = 0; i < 64; ++i)
        handles.push_back(pool.submit<int>([i] { return i; }));
    for (auto& h : handles)
        EXPECT_TRUE(h.waitForDone(5000));
    const auto st = statsOf(pool);
    EXPECT_EQ(st.steals, 0u);
    EXPECT_EQ(st.localPops, 0u);
    EXPECT_EQ(st.globalTasksTaken, 64u);
    pool.shutdown();
}

namespace {

/// Median of a sample vector (the samples are sorted in place first).
double medianOf(std::vector<double>& samples) {
    std::sort(samples.begin(), samples.end());
    return samples[samples.size() / 2];
}

double runOneRound(CtSchedulingPolicy policy, int tasks,
                   std::uint64_t* popCalls) {
    CtThreadPool pool;
    pool.start(2, policy);
    std::vector<CtTaskHandle<int>> handles;
    handles.reserve(tasks);
    const auto begin = std::chrono::steady_clock::now();
    for (int i = 0; i < tasks; ++i)
        handles.push_back(pool.submit<int>([i] { return i; }));
    for (auto& h : handles)
        EXPECT_TRUE(h.waitForDone(5000));
    const auto end = std::chrono::steady_clock::now();
    const auto st = statsOf(pool);
    *popCalls = st.globalPopCalls;
    pool.shutdown();
    return std::chrono::duration<double, std::milli>(end - begin).count();
}

} // namespace

TEST_CASE(ws_perf_vs_sharedqueue) {
    constexpr int kTasks = 512;
    constexpr int kRounds = 21;
    std::vector<double> sharedTimes, wsTimes;
    std::uint64_t sharedPops = 0, wsPops = 0;

    for (int round = 0; round < kRounds; ++round) {
        std::uint64_t roundShared = 0, roundWs = 0;
        sharedTimes.push_back(
            runOneRound(CtSchedulingPolicy::kSharedQueue, kTasks, &roundShared));
        wsTimes.push_back(
            runOneRound(CtSchedulingPolicy::kWorkStealing, kTasks, &roundWs));
        EXPECT_TRUE(roundWs < roundShared); // paired per-round structural assertion
        sharedPops = roundShared;
        wsPops = roundWs;
    }
    std::printf("[PERF] global pop calls: shared=%llu work-stealing=%llu (last round)\n",
                static_cast<unsigned long long>(sharedPops),
                static_cast<unsigned long long>(wsPops));
    std::printf("[PERF] median wall time (ms): shared=%.3f work-stealing=%.3f\n",
                medianOf(sharedTimes), medianOf(wsTimes));
}
