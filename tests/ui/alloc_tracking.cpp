// alloc_tracking.cpp - single anchor for the ui_tests allocation counters.
// The counting operator new/delete pair is defined ONCE for the whole test
// binary; other test TUs only declare the counters via alloc_tracking.h.
// Hand-written test double; no mock framework (project rule).

#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <new>

#include "alloc_tracking.h"

std::atomic<std::size_t> g_allocCount{0};
std::atomic<bool> g_counting{false};

void* operator new(std::size_t size) {
    if (g_counting.load(std::memory_order_relaxed))
        g_allocCount.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(size == 0 ? 1 : size);
    if (!p)
        throw std::bad_alloc();
    return p;
}

void* operator new[](std::size_t size) {
    if (g_counting.load(std::memory_order_relaxed))
        g_allocCount.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(size == 0 ? 1 : size);
    if (!p)
        throw std::bad_alloc();
    return p;
}

void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }
