// MT4 promise tests: external settlement, cancellation, races, trace,
// exception safety and event-bridge integration.
// Hand-written test doubles, no mock framework (project rule).

#include <atomic>
#include <chrono>
#include <exception>
#include <memory>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

#include "thread/ct_promise.h"
#include "thread/ct_task_event_bridge.h"
#include "thread/ct_thread_pool.h"
#include "event/ct_dispatcher.h"
#include "event/ct_event_loop.h"
#include "event/ct_event_set.h"
#include "event/ct_receiver.h"
#include "test_harness.h"

using crisp::event::CtDispatcher;
using crisp::event::CtEvent;
using crisp::event::CtEventLoop;
using crisp::event::CtEventSet;
using crisp::event::CtReceiver;
using crisp::thread::CtFuture;
using crisp::thread::CtPromise;
using crisp::thread::CtTaskDone;
using crisp::thread::CtTaskEventBridge;
using crisp::thread::CtTaskPhase;
using crisp::thread::CtTaskRecord;
using crisp::thread::CtThreadPool;
using crisp::thread::CtTaskTrace;

CRISP_EVENT_TYPE(crisp::thread::CtTaskDone<int>, "CtTaskDone<int>");
using BridgeEventSet = CtEventSet<CtTaskDone<int>>;
using BridgeDispatcher = CtDispatcher<BridgeEventSet>;

namespace {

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

std::size_t countPhase(const CtTaskTrace& trace, CtTaskPhase phase,
                       std::uint64_t taskId) {
    std::vector<CtTaskRecord> recs(128);
    const std::size_t n = trace.copyOut(recs.data(), recs.size());
    std::size_t count = 0;
    for (std::size_t i = 0; i < n; ++i)
        if (recs[i].phase == phase && recs[i].taskId == taskId)
            ++count;
    return count;
}

/// Move constructor throws: forces the exception fallback inside
/// fulfillFromPromise() (the caller passes an lvalue so the parameter copy
/// succeeds and the throw happens while storing the result).
struct ThrowingMove {
    explicit ThrowingMove(int v) : value(v) {}
    ThrowingMove(const ThrowingMove&) = default;
    ThrowingMove(ThrowingMove&& other) : value(other.value) {
        if (s_moves.fetch_add(1) == 1)
            throw std::runtime_error("move");
    }
    static inline std::atomic<int> s_moves{0};
    int value;
};

/// The second move blocks until released, so phase stays kRunning inside
/// fulfillFromPromise() (the first move builds the CtResult parameter).
struct BlockingMove {
    explicit BlockingMove(std::atomic<bool>* flag) : release(flag) {}
    BlockingMove(const BlockingMove& other) : release(other.release) {}
    BlockingMove(BlockingMove&& other) : release(other.release) {
        if (s_moves.fetch_add(1) > 0) {
            while (!release->load(std::memory_order_acquire))
                std::this_thread::yield();
        }
    }
    static inline std::atomic<int> s_moves{0};
    std::atomic<bool>* release;
};

class DoneSink : public CtReceiver {
public:
    DoneSink(std::atomic<int>* count, std::atomic<int>* value)
        : m_count(count), m_value(value) {}

    void onDone(const CtEvent<CtTaskDone<int>>& ev) {
        m_count->fetch_add(1);
        if (ev.payload().result)
            m_value->store(std::get<int>(*ev.payload().result));
    }

private:
    std::atomic<int>* m_count;
    std::atomic<int>* m_value;
};

} // namespace

TEST_CASE(promise_value_settles_future) {
    CtPromise<int> promise;
    auto future = promise.getFuture();
    std::atomic<int> fired{0};
    future.setNotifier([&] { fired.fetch_add(1); });
    EXPECT_TRUE(promise.setValue(42));
    EXPECT_TRUE(future.waitReady(5000));
    EXPECT_EQ(future.phase(), CtTaskPhase::kCompleted);
    EXPECT_EQ(std::get<int>(future.result()), 42);
    EXPECT_TRUE(waitUntil([&] { return fired.load() == 1; }));
}

TEST_CASE(promise_exception_settles_future) {
    CtPromise<int> promise;
    auto future = promise.getFuture();
    EXPECT_TRUE(promise.setException(std::make_exception_ptr(std::runtime_error("boom"))));
    EXPECT_TRUE(future.waitReady(5000));
    auto* ex = std::get_if<std::exception_ptr>(&future.result());
    EXPECT_TRUE(ex != nullptr);
    if (ex) {
        bool caught = false;
        try { std::rethrow_exception(*ex); } catch (const std::runtime_error&) { caught = true; }
        EXPECT_TRUE(caught);
    }
}

TEST_CASE(promise_result_move_throws) {
    CtPromise<ThrowingMove> promise;
    auto future = promise.getFuture();
    ThrowingMove::s_moves.store(0);
    ThrowingMove value(7);
    EXPECT_TRUE(promise.setValue(value)); // copy into parameter, throw on store
    EXPECT_TRUE(future.waitReady(5000));
    EXPECT_EQ(future.phase(), CtTaskPhase::kCompleted);
    EXPECT_TRUE(std::holds_alternative<std::exception_ptr>(future.result()));
}

TEST_CASE(promise_cancel_settles_cancelled) {
    CtTaskTrace trace;
    CtPromise<int> promise(&trace);
    auto future = promise.getFuture();
    const auto id = future.id();
    EXPECT_TRUE(promise.cancel());
    EXPECT_FALSE(promise.cancel());
    EXPECT_TRUE(future.waitReady(5000));
    EXPECT_EQ(future.phase(), CtTaskPhase::kCancelled);
    EXPECT_GE(countPhase(trace, CtTaskPhase::kCancelled, id), 1u);
}

TEST_CASE(promise_destruction_cancels_unsettled) {
    CtFuture<int> future;
    {
        CtPromise<int> promise;
        future = promise.getFuture();
    }
    EXPECT_TRUE(future.waitReady(5000));
    EXPECT_EQ(future.phase(), CtTaskPhase::kCancelled);
}

TEST_CASE(promise_future_destruction_cancels) {
    CtPromise<int> promise;
    {
        auto future = promise.getFuture();
        EXPECT_TRUE(future.valid());
    }
    EXPECT_FALSE(promise.setValue(1));
    EXPECT_FALSE(promise.cancel());
}

TEST_CASE(promise_first_settle_wins) {
    CtPromise<int> promise;
    auto future = promise.getFuture();
    std::atomic<int> winners{0};
    std::vector<std::thread> threads;
    for (int i = 0; i < 8; ++i) {
        threads.emplace_back([&, i] {
            if (promise.setValue(i))
                winners.fetch_add(1);
        });
    }
    for (auto& t : threads)
        t.join();
    EXPECT_EQ(winners.load(), 1);
    EXPECT_TRUE(future.waitReady(5000));
    EXPECT_EQ(future.phase(), CtTaskPhase::kCompleted);
}

TEST_CASE(promise_future_cancel_during_settle) {
    CtPromise<BlockingMove> promise;
    auto future = promise.getFuture();
    std::atomic<bool> release{false};
    std::atomic<bool> settled{false};
    BlockingMove::s_moves.store(0);
    BlockingMove value(&release);
    std::thread setter([&] { settled.store(promise.setValue(value)); });
    EXPECT_TRUE(waitUntil([&] { return future.phase() == CtTaskPhase::kRunning; }));
    std::thread canceller([&] { future.cancel(); });
    release.store(true);
    setter.join();
    canceller.join();
    EXPECT_TRUE(settled.load());
    EXPECT_TRUE(future.waitReady(5000));
    EXPECT_EQ(future.phase(), CtTaskPhase::kCompleted);
}

TEST_CASE(promise_getfuture_is_move_only) {
    CtPromise<int> promise;
    auto first = promise.getFuture();
    auto second = promise.getFuture();
    EXPECT_TRUE(first.valid());
    EXPECT_FALSE(second.valid());

    CtFuture<int> moved(std::move(first));
    EXPECT_FALSE(first.valid());
    EXPECT_TRUE(moved.valid());

    CtPromise<int> other;
    auto otherFuture = other.getFuture();
    other = std::move(promise);
    EXPECT_TRUE(otherFuture.waitReady(5000));
    EXPECT_EQ(otherFuture.phase(), CtTaskPhase::kCancelled); // old promise settled
}

TEST_CASE(promise_wired_to_event_bridge) {
    CtThreadPool pool;
    pool.start(1);
    auto dispatcher = std::make_shared<BridgeDispatcher>();
    CtEventLoop loop;
    loop.attachToCurrentThread();
    loop.setDispatcher(dispatcher);
    std::atomic<int> received{0}, value{0};
    auto sink = std::make_shared<DoneSink>(&received, &value);
    auto token = dispatcher->addHandler<CtTaskDone<int>>(
        sink, [&sink](CtEvent<CtTaskDone<int>>& ev) { sink->onDone(ev); });

    CtTaskEventBridge<BridgeEventSet, int> bridge(dispatcher);
    CtPromise<int> promise(&pool.taskTrace());
    auto wired = bridge.onThread(promise.getFuture(),
                                 crisp::event::currentThreadId());
    EXPECT_TRUE(promise.setValue(123));
    EXPECT_TRUE(wired.waitReady(5000));
    std::thread quitThread([&] {
        const auto deadline = std::chrono::steady_clock::now() +
                              std::chrono::seconds(5);
        while (received.load() == 0 &&
               std::chrono::steady_clock::now() < deadline)
            std::this_thread::yield();
        loop.quit();
    });
    loop.exec();
    quitThread.join();
    EXPECT_EQ(received.load(), 1);
    EXPECT_EQ(value.load(), 123);
    pool.shutdown();
}

TEST_CASE(promise_bridge_delivery_failure_trace) {
    CtThreadPool pool;
    pool.start(1);
    auto dispatcher = std::make_shared<BridgeDispatcher>();
    CtTaskEventBridge<BridgeEventSet, int> bridge(dispatcher);
    bridge.setTaskTrace(&pool.taskTrace());

    crisp::event::CtThreadId bogus = 0;
    std::thread dead([&] { bogus = crisp::event::currentThreadId(); });
    dead.join();

    CtPromise<int> promise(&pool.taskTrace());
    auto wired = promise.getFuture();
    const auto id = wired.id();
    auto bridged = bridge.onThread(std::move(wired), bogus);
    EXPECT_TRUE(promise.setValue(5));
    EXPECT_TRUE(bridged.waitReady(5000));
    EXPECT_TRUE(waitUntil([&] {
        return countPhase(pool.taskTrace(), CtTaskPhase::kDropped, id) >= 1 &&
               countPhase(pool.taskTrace(), CtTaskPhase::kCompleted, id) >= 1;
    }));
    std::vector<CtTaskRecord> recs(128);
    const std::size_t n = pool.taskTrace().copyOut(recs.data(), recs.size());
    std::size_t droppedAt = n, completedAt = n;
    for (std::size_t i = 0; i < n; ++i) {
        if (recs[i].taskId != id)
            continue;
        if (recs[i].phase == CtTaskPhase::kDropped && droppedAt == n)
            droppedAt = i;
        if (recs[i].phase == CtTaskPhase::kCompleted && completedAt == n)
            completedAt = i;
    }
    EXPECT_TRUE(droppedAt < completedAt && completedAt < n);
    pool.shutdown();
}

TEST_CASE(promise_trace_fields) {
    CtTaskTrace trace;
    CtPromise<int> promise(&trace);
    auto future = promise.getFuture();
    const auto id = future.id();
    EXPECT_TRUE(promise.setValue(8));
    EXPECT_TRUE(future.waitReady(5000));
    EXPECT_TRUE(waitUntil([&] {
        return countPhase(trace, CtTaskPhase::kCompleted, id) >= 1;
    }));
    std::vector<CtTaskRecord> recs(128);
    const std::size_t n = trace.copyOut(recs.data(), recs.size());
    bool found = false;
    for (std::size_t i = 0; i < n && !found; ++i) {
        if (recs[i].taskId != id || recs[i].phase != CtTaskPhase::kCompleted)
            continue;
        found = true;
        EXPECT_EQ(recs[i].workerThread, 0u);
        EXPECT_NE(recs[i].settleThread, 0u);
        EXPECT_FALSE(recs[i].cancelByOwner);
    }
    EXPECT_TRUE(found);
}
