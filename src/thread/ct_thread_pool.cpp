// CtThreadPool: worker loop, lifecycle, task trace (see ct_thread_pool.h).

#include "ct_thread_pool.h"

#include <cassert>
#include <chrono>

namespace crisp::thread {

void CtThreadPool::start(std::size_t n, CtSchedulingPolicy policy) {
    // Check->create->spawn->commit ALL under m_submitMutex (MT1 MUST-1).
    std::lock_guard<std::mutex> lock(m_submitMutex);
    if (m_running.load(std::memory_order_acquire))
        return; // idempotent
    assert(!m_queue.closed() && "CtThreadPool: restart after shutdown is not supported");
    if (m_queue.closed())
        return;

    if (n == 0) {
        const auto hw = std::thread::hardware_concurrency();
        n = (hw == 0) ? 1 : (hw < 8 ? hw : 8);
    }

    m_policy = policy;
    std::vector<std::unique_ptr<CtTaskQueue>> locals;
    locals.reserve(n);
    for (std::size_t i = 0; i < n; ++i)
        locals.push_back(std::make_unique<CtTaskQueue>());

    // Publish the local queues BEFORE spawning: std::thread construction
    // establishes happens-before for everything sequenced before it, so
    // workers can safely read m_localQueues without an extra lock.
    m_localQueues.swap(locals);

    std::vector<CtWorker> spawned;
    spawned.reserve(n);
    try {
        for (std::size_t i = 0; i < n; ++i)
            spawned.push_back(CtWorker{std::thread([this, i] { workerLoop(i); }), i});
    } catch (...) {
        m_queue.close();
        for (auto& q : m_localQueues)
            q->close();
        for (auto& w : spawned)
            if (w.thread.joinable())
                w.thread.join();
        m_localQueues.clear();
        throw;
    }

    m_running.store(true, std::memory_order_release);
    m_workers.swap(spawned);
}

void CtThreadPool::shutdown() {
    {
        std::lock_guard<std::mutex> lock(m_submitMutex);
        if (!m_running.exchange(false, std::memory_order_acq_rel))
            return;
        m_queue.close();
        for (auto& q : m_localQueues)
            q->close();
        notifyIdleWorkers();
    }
    std::vector<CtWorker> workers;
    {
        std::lock_guard<std::mutex> lock(m_submitMutex);
        workers.swap(m_workers);
    }
    for (auto& w : workers)
        if (w.thread.joinable())
            w.thread.join();
}

CtThreadPool::~CtThreadPool() { shutdown(); }

void CtThreadPool::notifyIdleWorkers() noexcept {
    m_workGeneration.fetch_add(1, std::memory_order_release);
}

bool CtThreadPool::hasAnyWork() const noexcept {
    if (!m_queue.empty())
        return true;
    for (const auto& q : m_localQueues)
        if (!q->empty())
            return true;
    return false;
}

void CtThreadPool::waitForPoolWork() {
    const auto gen = m_workGeneration.load(std::memory_order_acquire);
    for (;;) {
        if (m_workGeneration.load(std::memory_order_acquire) != gen ||
            hasAnyWork() || m_queue.closed())
            break;
        m_idleParked.fetch_add(1, std::memory_order_relaxed);
        std::this_thread::sleep_for(std::chrono::microseconds(200));
        m_idleParked.fetch_sub(1, std::memory_order_relaxed);
    }
}

std::shared_ptr<CtTaskBase> CtThreadPool::tryTakeLocal(std::size_t selfIndex) noexcept {
    if (selfIndex >= m_localQueues.size())
        return nullptr;
    return m_localQueues[selfIndex]->tryPop();
}

std::shared_ptr<CtTaskBase> CtThreadPool::tryStealFromPeers(std::size_t selfIndex) noexcept {
    const std::size_t count = m_localQueues.size();
    if (count < 2)
        return nullptr;
    const std::size_t start = m_stealCursor.fetch_add(1, std::memory_order_relaxed) % count;
    for (std::size_t i = 0; i < count - 1; ++i) {
        const std::size_t victim = (start + i) % count;
        if (victim == selfIndex)
            continue;
        auto task = m_localQueues[victim]->trySteal();
        if (task)
            return task;
    }
    return nullptr;
}

bool CtThreadPool::refillLocalFromGlobal(std::size_t selfIndex) {
    waitForPoolWork();
    if (selfIndex >= m_localQueues.size())
        return m_queue.closed() && !hasAnyWork();
    detail::CtTaskNode* first = nullptr;
    detail::CtTaskNode* last = nullptr;
    const std::size_t taken = m_queue.tryPopDetach(first, last, kBatchSize);
    if (taken == 0)
        return m_queue.closed() && !hasAnyWork();
    m_localQueues[selfIndex]->attachChain(first, last);
    if (taken > 1)
        notifyIdleWorkers(); // wake peers so they can steal from our local queue
    return false;
}

void CtThreadPool::runOneTask(std::shared_ptr<CtTaskBase> task,
                              crisp::event::CtThreadId self) {
    if (!task->tryStart())
        return;
    const std::uint64_t tStart = detail::nowUs();
    const std::uint64_t latencyUs = tStart - task->submitTimeUs;
    {
        CtTaskRecord running;
        running.phase = CtTaskPhase::kRunning;
        running.taskId = task->id();
        running.submitThread = task->submitThreadId;
        running.workerThread = self;
        running.queuedLatencyUs = latencyUs;
        m_trace.record(running);
    }
    task->runVoid();
    const std::uint64_t tEnd = detail::nowUs();
    const bool wasCancelled = task->cancelled();
    if (wasCancelled)
        task->finishCancelled();
    else
        task->finishCompleted();
    task->fireCompletion();
    CtTaskRecord rec;
    rec.phase = task->phase();
    rec.taskId = task->id();
    rec.submitThread = task->submitThreadId;
    rec.workerThread = self;
    rec.queuedLatencyUs = latencyUs;
    rec.runDurationUs = tEnd - tStart;
    rec.cancelByOwner = wasCancelled;
    m_trace.record(rec);
}

void CtThreadPool::workerLoop(std::size_t selfIndex) {
    const crisp::event::CtThreadId self = crisp::event::currentThreadId();
    for (;;) {
        std::shared_ptr<CtTaskBase> task;
        if (m_policy == CtSchedulingPolicy::kSharedQueue) {
            m_queue.waitForTask();
            task = m_queue.tryPop();
            if (!task && m_queue.closed() && m_queue.empty())
                return;
        } else {
            task = tryTakeLocal(selfIndex);
            if (!task)
                task = tryStealFromPeers(selfIndex);
            if (!task) {
                if (refillLocalFromGlobal(selfIndex) && !hasAnyWork())
                    return;
                continue;
            }
        }
        if (!task)
            continue;
        assert(!task->isPromiseTask() && "a promise task must never be queued");
        runOneTask(std::move(task), self);
    }
}

void CtThreadPool::recordTaskTrace(CtTaskBase* task, CtTaskPhase phase,
                                   crisp::event::CtThreadId thread,
                                   std::uint64_t latencyUs, std::uint64_t runUs,
                                   bool cancelByOwner) {
    CtTaskRecord rec;
    rec.phase = phase;
    rec.taskId = task->id();
    rec.submitThread = task->submitThreadId;
    rec.workerThread = thread;
    rec.queuedLatencyUs = latencyUs;
    rec.runDurationUs = runUs;
    rec.cancelByOwner = cancelByOwner;
    m_trace.record(rec);
}

void CtThreadPool::copySchedulingStats(CtSchedulingStats* out) const noexcept {
    if (!out)
        return;
    CtQueueStats qs{};
    m_queue.copyStats(&qs);
    out->globalPush = qs.push;
    out->globalPopCalls = qs.popCalls;
    out->globalTasksTaken = qs.tasksTaken;
    out->localPops = 0;
    out->steals = 0;
    for (const auto& q : m_localQueues) {
        q->copyStats(&qs);
        out->localPops += qs.popCalls;
        out->steals += qs.steals;
    }
    out->idleParked = m_idleParked.load(std::memory_order_relaxed);
}

} // namespace crisp::thread
