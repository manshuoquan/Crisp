#pragma once

// CtTask<T>: strong-typed, cancellable unit of work for CtThreadPool.
//
// Part of the CRISP threading subsystem (crisp::thread). Implements
// docs/threading/03-rewrite-proposal.md §3.2/§3.3:
//  - intrusive doubly-linked node embedded in the task (zero heap per task
//    for the node itself);
//  - atomic state machine kSubmitted -> kRunning -> kCompleted/kCancelled;
//  - cooperative cancellation via CtCancelToken + RAII owner handle;
//  - strong-typed result variant<T, std::exception_ptr> (replaces
//    QRunnable's void* type erasure, §1.3 principle #1).
//
// A CtTask is NON-movable and NON-copyable: its address is the node address
// (design §5 risk table). Tasks are owned via shared_ptr<CtTask<T>>.

#include <atomic>
#include <chrono>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <type_traits>
#include <utility>
#include <variant>

#include "event/ct_thread_affinity.h" // crisp::event::CtThreadId (reused)
#include "ct_thread_trace.h"    // CtTaskPhase, CtTaskRecord, CtTaskId

namespace crisp::thread {

// Forward: CtTaskNode stores a base pointer + shared holder + owning queue.
class CtTaskBase;
class CtTaskQueue;
template <typename T>
class CtTask;

/// Completion notifier registered by the event bridge: invoked ONCE when the
/// task reaches a terminal state (completed or cancelled), on the WORKER
/// thread, right after the terminal store. The bridge wraps this in a
/// postTo() to the target thread — the worker never calls user code directly
/// (design §3.1 rule 1). MUST be cheap and non-blocking.
using CtCompletionNotifier = std::function<void()>;

/// Result of a CtTask: either the value T or the exception that escaped run().
/// Strong-typed replacement for QRunnable's implicit member-field results.
template <typename T>
using CtResult = std::variant<T, std::exception_ptr>;

/// Cooperative cancellation token handed to a running task. The task polls
/// isCancelled() at safe points and returns early if requested. No forced
/// thread kill (design §3.3 discipline).
///
/// LIFETIME (code-review SUGGEST): the token is only valid DURING the task
/// body's execution (it points at the task's own cancellation flag). It must
/// never escape run() (no storing, no capture into other threads).
class CtCancelToken {
public:
    explicit CtCancelToken(const std::atomic<bool>* cancelled) noexcept
        : m_cancelled(cancelled) {}

    /// True if the owning future/handle requested cancellation.
    bool isCancelled() const noexcept {
        return m_cancelled && m_cancelled->load(std::memory_order_relaxed);
    }

private:
    const std::atomic<bool>* m_cancelled = nullptr;
};

namespace detail {

/// Intrusive doubly-linked list node embedded in every CtTask (§3.2).
/// Owned by the task itself; the queue links/unlinks nodes without any
/// per-task heap allocation. The queue keeps a shared_ptr in `holder` for
/// as long as the node is linked (audit MUST-1: worker holds a reference
/// across runVoid + trace so the owner handle cannot free a running task).
struct CtTaskNode {
    CtTaskNode* prev = nullptr;
    CtTaskNode* next = nullptr;
    bool linked = false;              ///< true while the node is in a queue list
    CtTaskBase* owner = nullptr;      ///< owning task (node -> task on pop/unlink)
    std::shared_ptr<CtTaskBase> holder; ///< queue-side reference (linked only)
    std::atomic<CtTaskQueue*> ownerQueue{nullptr}; ///< owning queue (under its lock)
};

} // namespace detail

/// Type-erased task interface: the pool and queue need only lifecycle + node
/// access + a run entry point. Concrete CtTask<T> derives from this.
class CtTaskBase {
public:
    virtual ~CtTaskBase() = default;

    virtual std::uint64_t priority() const noexcept = 0;
    virtual CtTaskId id() const noexcept = 0;
    virtual CtTaskPhase phase() const noexcept = 0;
    virtual bool isDone() const noexcept = 0;
    virtual bool cancelled() const noexcept = 0;
    virtual void requestCancel() noexcept = 0;
    virtual detail::CtTaskNode& node() noexcept = 0;

    /// False for pool tasks; promise-mode CtTask<T> overrides to true.
    virtual bool isPromiseTask() const noexcept { return false; }

    /// Run the body with a cooperative token and store the result.
    /// Worker-side only (asserted). Called AFTER tryStart() succeeded.
    virtual void runVoid() = 0;

    /// Transition kSubmitted -> kRunning (CAS). Worker-side only.
    virtual bool tryStart() noexcept = 0;

    /// Transition kSubmitted -> kCancelled (CAS). Owner-handle side: succeeds
    /// only if the worker has not yet started the task (audit MUST-1: if the
    /// worker already CAS'd to kRunning, the handle must NOT overwrite the
    /// terminal state — it falls back to join semantics).
    virtual bool tryCancelFromSubmitted() noexcept = 0;

    /// Fire the completion notifier from the OWNER-CANCEL path (audit
    /// MUST): after tryCancelFromSubmitted() succeeds, the worker will skip
    /// the task (CAS fails) and NEVER call fireCompletion() — the owner must
    /// fire it (and break the notifier's self-hold) instead, so a wired
    /// future still receives its kCancelled done event and the
    /// task->notifier->task shared_ptr cycle is released.
    void fireCompletionFromOwnerCancel();

    virtual void finishCompleted() noexcept = 0;
    virtual void finishCancelled() noexcept = 0;

    /// Register a completion notifier (MT2 bridge hook): invoked at most
    /// once when the task reaches a terminal state. If the task is ALREADY
    /// terminal when registered, the notifier fires IMMEDIATELY on the
    /// calling thread; otherwise it fires on the worker thread (right after
    /// the terminal store) — or on the OWNER-CANCEL thread when the task is
    /// cancelled while still queued (audit MUST). The event bridge wraps
    /// this in a postTo() to the target thread (design §3.1 rule 1: the
    /// worker NEVER calls user code directly — it only posts).
    /// Thread-safe (registration may race completion; at most one fire).
    void setCompletionNotifier(CtCompletionNotifier notifier);

    /// Fire the completion notifier (worker-side, after terminal store).
    /// CONTRACT (audit W2): must be called AFTER finishCompleted()/
    /// finishCancelled() — the terminal store's release establishes
    /// happens-before with the notifier's phase() acquire-load, so the
    /// notifier safely observes all prior writes (incl. m_result). Notifiers
    /// are invoked exactly once; exceptions from a notifier are swallowed
    /// (audit W3 — a throwing notifier must not kill the worker).
    void fireCompletion();

    /// Submit timestamp (us, steady clock) — set by the pool on submit so
    /// the worker can compute queued latency (§3.4). Base-level storage.
    std::uint64_t submitTimeUs = 0;

    /// Submitting thread OS id — set by the pool on submit for trace.
    crisp::event::CtThreadId submitThreadId = 0;

protected:
    std::mutex m_completionMutex;        ///< guards m_completion (once)
    CtCompletionNotifier m_completion;   ///< bridge callback
    bool m_completionFired = false;      ///< fired at most once
};

/// Tag selecting promise mode: the task has no body and its result is set
/// externally by CtPromise<T> from any thread.
struct CtPromiseInit {};

namespace detail {

/// Process-wide fallback result for catastrophic allocation failure while
/// settling a promise. Built once before the winning CAS; copying an
/// exception_ptr is noexcept and never touches T.
template <typename T>
const std::exception_ptr& promiseFailureFallback() {
    static const std::exception_ptr s_ex =
        std::make_exception_ptr(std::bad_alloc());
    return s_ex;
}

/// Typed terminal guard: after tryStart() succeeded, every exit path settles
/// exactly once. All possibly throwing calls are individually caught so a
/// destructor can never terminate.
template <typename T>
class CtSettleGuard {
public:
    CtSettleGuard(CtTask<T>* task, CtTaskPhase phase) noexcept
        : m_task(task), m_phase(phase) {}
    ~CtSettleGuard() noexcept {
        m_task->finishCompleted(); // noexcept
        try { m_task->fireCompletion(); } catch (...) {}
        try { m_task->recordPromiseSettle(m_phase); } catch (...) {}
    }
    CtSettleGuard(const CtSettleGuard&) = delete;
    CtSettleGuard& operator=(const CtSettleGuard&) = delete;

private:
    CtTask<T>* m_task;
    CtTaskPhase m_phase;
};

} // namespace detail

/// A cancellable unit of work with strong-typed result. Non-movable,
/// non-copyable; owned via shared_ptr (address == node address).
template <typename T>
class CtTask final : public CtTaskBase {
public:
    /// `fn` is the task body. The task is SUBMITTED (not queued) until pushed.
    template <typename Fn>
    explicit CtTask(Fn&& fn, std::uint64_t priority = 0)
        : m_fn([fn = std::decay_t<Fn>(std::forward<Fn>(fn))](CtCancelToken&) mutable {
              return CtResult<T>(fn());
          }),
          m_priority(priority) {}

    /// Task body with cooperative-token overload.
    template <typename Fn>
    CtTask(Fn&& fn, std::uint64_t priority, std::in_place_t /*token-aware*/)
        : m_fn([fn = std::decay_t<Fn>(std::forward<Fn>(fn))](CtCancelToken& tok) mutable {
              return CtResult<T>(fn(tok));
          }),
          m_priority(priority) {}

    /// Promise mode: no body; result is supplied by fulfillFromPromise().
    explicit CtTask(CtPromiseInit) noexcept : m_isPromise(true) {}

    CtTask(const CtTask&) = delete;
    CtTask& operator=(const CtTask&) = delete;
    CtTask(CtTask&&) = delete;
    CtTask& operator=(CtTask&&) = delete;
    ~CtTask() override = default;

    // ---- CtTaskBase ----
    std::uint64_t priority() const noexcept override { return m_priority; }
    CtTaskId id() const noexcept override { return m_taskId; }

    CtTaskPhase phase() const noexcept override {
        return static_cast<CtTaskPhase>(m_phase.load(std::memory_order_acquire));
    }

    bool isDone() const noexcept override {
        const auto p = phase();
        return p == CtTaskPhase::kCompleted || p == CtTaskPhase::kCancelled;
    }

    bool cancelled() const noexcept override {
        return m_cancelled.load(std::memory_order_acquire);
    }

    void requestCancel() noexcept override {
        m_cancelled.store(true, std::memory_order_release);
    }

    detail::CtTaskNode& node() noexcept override {
        m_node.owner = this; // back-pointer for node -> task (queue pops)
        return m_node;
    }

    bool isPromiseTask() const noexcept override { return m_isPromise; }

    /// Settle a promise-mode task. First caller wins via the tryStart() CAS.
    /// Guarantees kCompleted always has a result (three-layer fallback).
    bool fulfillFromPromise(CtResult<T> result) {
        const std::exception_ptr& fallback = detail::promiseFailureFallback<T>();
        if (!tryStart())
            return false;
        detail::CtSettleGuard<T> guard(this, CtTaskPhase::kCompleted);
        try {
            m_result.emplace(std::move(result));
        } catch (...) {
            try {
                m_result.emplace(std::in_place_index<1>, std::current_exception());
            } catch (...) {
                m_result.emplace(std::in_place_index<1>, fallback);
            }
        }
        return true;
    }

    /// Attach the optional trace used for promise settlement records.
    void setPromiseTrace(CtTaskTrace* trace) noexcept { m_promiseTrace = trace; }

    /// Record one promise terminal trace record (no-op without a trace).
    void recordPromiseSettle(CtTaskPhase phase) {
        if (!m_promiseTrace)
            return;
        CtTaskRecord rec;
        rec.phase = phase;
        rec.taskId = id();
        rec.submitThread = submitThreadId;
        rec.workerThread = 0; // no worker executes a promise task
        rec.settleThread = crisp::event::currentThreadId();
        rec.queuedLatencyUs = 0;
        rec.runDurationUs = 0;
        rec.cancelByOwner = (phase == CtTaskPhase::kCancelled);
        m_promiseTrace->record(rec);
    }

    void runVoid() override {
        assert(phase() == CtTaskPhase::kRunning &&
               "CtTask::runVoid must be called only by the worker after CAS");
        assert(!m_isPromise && "a promise task must never be run by a worker");
        CtCancelToken token(&m_cancelled);
        try {
            m_result.emplace(m_fn(token)); // fn returns CtResult<T> (variant)
        } catch (...) {
            m_result.emplace(std::in_place_index<1>, std::current_exception());
        }
    }
    bool tryStart() noexcept override {
        CtTaskPhase expected = CtTaskPhase::kSubmitted;
        return m_phase.compare_exchange_strong(
            expected, CtTaskPhase::kRunning, std::memory_order_acq_rel);
    }

    bool tryCancelFromSubmitted() noexcept override {
        CtTaskPhase expected = CtTaskPhase::kSubmitted;
        return m_phase.compare_exchange_strong(
            expected, CtTaskPhase::kCancelled, std::memory_order_acq_rel);
    }

    void finishCompleted() noexcept override {
        m_phase.store(CtTaskPhase::kCompleted, std::memory_order_release);
    }

    void finishCancelled() noexcept override {
        m_phase.store(CtTaskPhase::kCancelled, std::memory_order_release);
    }

    /// Block until a terminal state (kCompleted/kCancelled), with timeout.
    /// Returns true if the task is done when the call returns. A bounded
    /// sleep loop avoids MinGW-w64 8.1 winpthread condition-variable deadlocks.
    bool waitForDone(std::uint32_t timeoutMs = UINT32_MAX) {
        auto deadline = std::chrono::steady_clock::time_point::max();
        if (timeoutMs != UINT32_MAX)
            deadline = std::chrono::steady_clock::now() +
                       std::chrono::milliseconds(timeoutMs);
        while (!isDone()) {
            if (std::chrono::steady_clock::now() >= deadline)
                break;
            std::this_thread::sleep_for(std::chrono::microseconds(100));
        }
        return isDone();
    }

    // ---- typed accessors (consumer side) ----

    /// The task result: value or exception. Only valid when phase() ==
    /// kCompleted (asserts otherwise) AND while the owning handle/task is
    /// alive (code-review SUGGEST-2: the returned reference points into the
    /// task's own storage). No default-construction requirement on T
    /// (code-review WARN-3 fix).
    const CtResult<T>& result() const noexcept {
        assert(m_result.has_value() &&
               "CtTask::result before completion");
        return *m_result;
    }

    void setTaskId(CtTaskId id) noexcept { m_taskId = id; }

private:
    std::function<CtResult<T>(CtCancelToken&)> m_fn; ///< erased body
    std::atomic<CtTaskPhase> m_phase{CtTaskPhase::kSubmitted};
    std::atomic<bool> m_cancelled{false};
    std::optional<CtResult<T>> m_result; ///< worker-written (code-review WARN-3: no T default-construction requirement)
    detail::CtTaskNode m_node; ///< intrusive node (address stable)
    std::uint64_t m_priority = 0;
    CtTaskId m_taskId = 0;
    bool m_isPromise = false;            ///< true for externally settled tasks
    CtTaskTrace* m_promiseTrace = nullptr; ///< non-owning; may be null
};

} // namespace crisp::thread