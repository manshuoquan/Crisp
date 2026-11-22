#pragma once

// CtPromise<T>: producer-side handle for externally settled results (MT4).
//
// A promise owns a promise-mode CtTask<T> (no body). Any thread can settle it
// with a value, an exception, or cancellation; the paired CtFuture<T> observes
// the same terminal state through the existing task/handle machinery. The
// task is NEVER submitted to a pool.

#include <exception>
#include <memory>
#include <utility>

#include "ct_future.h"      // CtFuture<T>, CtResult<T>
#include "ct_task.h"        // CtTask<T>, CtPromiseInit
#include "ct_thread_pool.h" // detail::taskIdCounter/nowUs, CtTaskHandle<T>

namespace crisp::thread {

/// Producer handle for a result that is produced outside a pool task.
/// Move-only. First settle wins; dropping either side settles cancellation.
template <typename T>
class CtPromise {
public:
    /// Creates an unsettled promise. `trace` is non-owning and may be null.
    /// If a bridge is attached, pass the SAME CtTaskTrace instance to it.
    explicit CtPromise(CtTaskTrace* trace = nullptr)
        : m_task(std::make_shared<CtTask<T>>(CtPromiseInit{})), m_trace(trace) {
        m_task->setTaskId(++detail::taskIdCounter());
        m_task->submitTimeUs = detail::nowUs();
        m_task->submitThreadId = crisp::event::currentThreadId();
        m_task->setPromiseTrace(trace);
        if (m_trace) {
            CtTaskRecord rec;
            rec.phase = CtTaskPhase::kSubmitted;
            rec.taskId = m_task->id();
            rec.submitThread = m_task->submitThreadId;
            m_trace->record(rec);
        }
    }

    /// Settles kCancelled when still unsettled, so a future cannot hang.
    ~CtPromise() { (void)settleCancelledFromPromise(); }

    CtPromise(CtPromise&&) noexcept = default;

    /// Move assignment settles the overwritten promise so an outstanding
    /// future can never be left unsettled.
    CtPromise& operator=(CtPromise&& other) noexcept {
        if (this != &other) {
            (void)settleCancelledFromPromise();
            m_task = std::move(other.m_task);
            m_futureIssued = other.m_futureIssued;
            m_trace = other.m_trace;
            other.m_futureIssued = false;
            other.m_trace = nullptr;
        }
        return *this;
    }
    CtPromise(const CtPromise&) = delete;
    CtPromise& operator=(const CtPromise&) = delete;

    /// Returns the single consumer future; later calls return an invalid one.
    CtFuture<T> getFuture() {
        if (!m_task || m_futureIssued)
            return CtFuture<T>{};
        m_futureIssued = true;
        return CtFuture<T>{CtTaskHandle<T>{m_task, nullptr}};
    }

    /// Settle with a value. Returns false if already settled or cancelled.
    bool setValue(T value) {
        if (!m_task)
            return false;
        return m_task->fulfillFromPromise(CtResult<T>(std::move(value)));
    }

    /// Settle with an exception. Returns false if already settled.
    bool setException(std::exception_ptr ex) {
        if (!m_task)
            return false;
        return m_task->fulfillFromPromise(
            CtResult<T>(std::in_place_index<1>, ex));
    }

    /// Cancel while still kSubmitted. kRunning means settling is in progress.
    bool cancel() noexcept { return settleCancelledFromPromise(); }

    bool valid() const noexcept { return static_cast<bool>(m_task); }

private:
    /// Shared winning-branch implementation for cancel() and the destructor.
    bool settleCancelledFromPromise() noexcept {
        if (!m_task || m_task->phase() != CtTaskPhase::kSubmitted ||
            !m_task->tryCancelFromSubmitted())
            return false;
        try {
            m_task->fireCompletionFromOwnerCancel();
        } catch (...) {
        }
        try {
            m_task->recordPromiseSettle(CtTaskPhase::kCancelled);
        } catch (...) {
        }
        return true;
    }

    std::shared_ptr<CtTask<T>> m_task;
    bool m_futureIssued = false;
    CtTaskTrace* m_trace = nullptr;
};

} // namespace crisp::thread
