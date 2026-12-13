// alloc_counter.cpp - global allocation counting (B-UI2 / W-UI3).

#include "alloc_counter.h"

#include <cstdlib>
#include <new>

namespace crisp::test {

std::atomic<std::size_t> g_allocCount{0};
std::atomic<bool> g_counting{false};

CtScopedAllocCounting::CtScopedAllocCounting() noexcept
    : m_before(g_allocCount.load(std::memory_order_relaxed)) {
    g_counting.store(true, std::memory_order_relaxed);
}

CtScopedAllocCounting::~CtScopedAllocCounting() {
    g_counting.store(false, std::memory_order_relaxed);
}

std::size_t CtScopedAllocCounting::count() const noexcept {
    return g_allocCount.load(std::memory_order_relaxed) - m_before;
}

} // namespace crisp::test

void* operator new(std::size_t size) {
    if (crisp::test::g_counting.load(std::memory_order_relaxed))
        crisp::test::g_allocCount.fetch_add(1, std::memory_order_relaxed);
    void* p = std::malloc(size == 0 ? 1 : size);
    if (p == nullptr)
        throw std::bad_alloc();
    return p;
}

void* operator new[](std::size_t size) { return ::operator new(size); }

void operator delete(void* p) noexcept { std::free(p); }
void operator delete[](void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
void operator delete[](void* p, std::size_t) noexcept { std::free(p); }

// Over-aligned overloads use posix_memalign on POSIX. MinGW-w64 has no
// posix_memalign; the runtime-provided aligned operators are used there
// instead (the scoped Wayland/X11 hot paths contain no over-aligned types).
#ifndef _WIN32
void* operator new(std::size_t size, std::align_val_t alignment) {
    if (crisp::test::g_counting.load(std::memory_order_relaxed))
        crisp::test::g_allocCount.fetch_add(1, std::memory_order_relaxed);
    void* p = nullptr;
    if (posix_memalign(&p, static_cast<std::size_t>(alignment), size) != 0)
        throw std::bad_alloc();
    return p;
}

void* operator new[](std::size_t size, std::align_val_t alignment) {
    return ::operator new(size, alignment);
}

void operator delete(void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete[](void* p, std::align_val_t) noexcept { std::free(p); }
void operator delete(void* p, std::size_t, std::align_val_t) noexcept {
    std::free(p);
}
void operator delete[](void* p, std::size_t, std::align_val_t) noexcept {
    std::free(p);
}
#endif // _WIN32
