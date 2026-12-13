#pragma once

// alloc_counter.h - per-binary new/delete counting for native platform tests.
// Linked ONLY by ui3_x11_platform_tests / ui3_wayland_platform_tests; no other
// ui test binary sees these global operator definitions (prevents multiple-
// definition conflicts).

#include <atomic>
#include <cstddef>

namespace crisp::test {

extern std::atomic<std::size_t> g_allocCount;
extern std::atomic<bool> g_counting;

class CtScopedAllocCounting {
public:
    CtScopedAllocCounting() noexcept;
    ~CtScopedAllocCounting();
    std::size_t count() const noexcept;

private:
    std::size_t m_before = 0;
};

} // namespace crisp::test
