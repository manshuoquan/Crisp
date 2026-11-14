// rhi_alloc_tracking.h - access to the rhi_tests allocation counter.
//
// Include this in a test TU that needs to prove a path is allocation-free.
// The counter itself lives in rhi_alloc_tracking.cpp (the single anchor TU
// that also defines operator new/delete for the binary).

#pragma once

#include <atomic>
#include <cstddef>

/// Total heap allocations made by this test binary so far.
std::atomic<std::size_t>& rhiAllocCount() noexcept;
