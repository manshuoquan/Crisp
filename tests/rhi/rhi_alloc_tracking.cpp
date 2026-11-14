// rhi_alloc_tracking.cpp - allocation-counter anchor for rhi_tests.
//
// Defines the global operator new/delete pair ONCE for this test binary so a
// test can assert "this path performs zero heap allocations" (RHI1a
// acceptance, docs/ui/11-rhi-architecture.md section 11 / G5).
//
// Same shape as tests/ui/alloc_tracking.h, but with its own definitions so
// the two test binaries stay independent.
//
// Hand-written test double; no mock framework (project rule).

#include <atomic>
#include <cstddef>
#include <cstdlib>
#include <new>

namespace {
std::atomic<std::size_t> g_allocCount{0};
}

/// Heap allocation counter, incremented by the operator new below.
std::atomic<std::size_t>& rhiAllocCount() noexcept { return g_allocCount; }

void* operator new(std::size_t size) {
    g_allocCount.fetch_add(1, std::memory_order_relaxed);
    if (void* p = std::malloc(size ? size : 1))
        return p;
    throw std::bad_alloc();
}

void operator delete(void* p) noexcept { std::free(p); }
void operator delete(void* p, std::size_t) noexcept { std::free(p); }
