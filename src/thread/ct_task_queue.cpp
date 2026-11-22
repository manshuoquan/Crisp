// CtTaskQueue: intrusive priority queue (see ct_task_queue.h).

#include "ct_task_queue.h"

#include <chrono>
#include <thread>

namespace crisp::thread {

namespace {

void linkBefore(detail::CtTaskNode* node, detail::CtTaskNode* next) {
    node->prev = next->prev;
    node->next = next;
    next->prev->next = node;
    next->prev = node;
    node->linked = true;
}

/// Detach a node from its current list. Clears linked and ownerQueue; the
/// queue-side holder reference is deliberately left intact for the caller.
void unlinkNode(detail::CtTaskNode* node) {
    node->prev->next = node->next;
    node->next->prev = node->prev;
    node->prev = node->next = nullptr;
    node->linked = false;
    node->ownerQueue.store(nullptr, std::memory_order_release);
}

CtTaskBase* nodeOwner(detail::CtTaskNode* node) { return node->owner; }

} // namespace

bool CtTaskQueue::push(const std::shared_ptr<CtTaskBase>& task) {
    {
        std::lock_guard<std::mutex> lock(m_mutex);
        if (m_closed)
            return false; // closed: reject (caller keeps ownership)
        // Priority insertion: append when the new priority is <= the last.
        if (m_count == 0 || nodeOwner(m_tail.prev)->priority() >= task->priority()) {
            task->node().holder = task;
            task->node().owner = task.get();
            linkBefore(&task->node(), &m_tail);
        } else {
            detail::CtTaskNode* cur = m_head.next;
            while (cur != &m_tail && nodeOwner(cur)->priority() >= task->priority())
                cur = cur->next;
            task->node().holder = task;
            task->node().owner = task.get();
            linkBefore(&task->node(), cur);
        }
        task->node().ownerQueue.store(this, std::memory_order_release);
        ++m_count;
        ++m_stats.push;
    }
    return true;
}

std::shared_ptr<CtTaskBase> CtTaskQueue::tryPop() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_head.next == &m_tail)
        return nullptr; // empty
    detail::CtTaskNode* node = m_head.next;
    unlinkNode(node);
    --m_count;
    ++m_stats.popCalls;
    ++m_stats.tasksTaken;
    auto task = std::move(node->holder);
    node->holder.reset();
    node->owner = nullptr;
    return task;
}

bool CtTaskQueue::unlink(CtTaskBase* task) {
    std::lock_guard<std::mutex> lock(m_mutex);
    detail::CtTaskNode& n = task->node();
    if (!n.linked ||
        n.ownerQueue.load(std::memory_order_acquire) != this)
        return false; // already popped, or a stale queue pointer
    unlinkNode(&n);
    --m_count;
    n.holder.reset();
    n.owner = nullptr;
    return true;
}

std::size_t CtTaskQueue::size() const noexcept {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_count;
}

bool CtTaskQueue::empty() const noexcept {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_count == 0;
}

void CtTaskQueue::close() {
    std::lock_guard<std::mutex> lock(m_mutex);
    m_closed = true;
}

bool CtTaskQueue::closed() const noexcept {
    std::lock_guard<std::mutex> lock(m_mutex);
    return m_closed;
}

void CtTaskQueue::waitForTask() {
    for (;;) {
        if (closed() || !empty())
            return;
        std::this_thread::sleep_for(std::chrono::microseconds(200));
    }
}

void CtTaskQueue::notifyAll() {
    // Compatibility no-op; see ct_task_queue.h for the toolchain rationale.
}

std::size_t CtTaskQueue::tryPopDetach(detail::CtTaskNode*& first,
                                      detail::CtTaskNode*& last,
                                      std::size_t max) {
    std::lock_guard<std::mutex> lock(m_mutex);
    first = last = nullptr;
    std::size_t taken = 0;
    while (taken < max && m_head.next != &m_tail) {
        detail::CtTaskNode* node = m_head.next;
        unlinkNode(node); // clears linked and ownerQueue, keeps holder/owner
        if (!first)
            first = node;
        else {
            last->next = node;
            node->prev = last;
        }
        last = node;
        ++taken;
    }
    if (taken == 0)
        return 0;
    m_count -= taken;
    m_stats.popCalls += 1;
    m_stats.tasksTaken += taken;
    return taken;
}

void CtTaskQueue::attachChain(detail::CtTaskNode* first,
                              detail::CtTaskNode* last) {
    if (!first || !last)
        return;
    std::lock_guard<std::mutex> lock(m_mutex);
    detail::CtTaskNode* cur = first;
    for (;;) {
        detail::CtTaskNode* next = cur->next;
        linkBefore(cur, &m_tail); // sets linked = true
        cur->ownerQueue.store(this, std::memory_order_release);
        ++m_count;
        if (cur == last)
            break;
        cur = next;
    }
}

std::shared_ptr<CtTaskBase> CtTaskQueue::trySteal() {
    std::lock_guard<std::mutex> lock(m_mutex);
    if (m_head.next == &m_tail)
        return nullptr;
    detail::CtTaskNode* node = m_tail.prev; // oldest / lowest priority
    unlinkNode(node);
    --m_count;
    ++m_stats.steals;
    auto task = std::move(node->holder);
    node->holder.reset();
    node->owner = nullptr;
    return task;
}

void CtTaskQueue::copyStats(CtQueueStats* out) const noexcept {
    if (!out)
        return;
    std::lock_guard<std::mutex> lock(m_mutex);
    *out = m_stats;
}

} // namespace crisp::thread
