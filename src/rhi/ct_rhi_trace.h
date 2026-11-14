#pragma once

// ct_rhi_trace.h - cross-frame RHI diagnostics ring (crisp::rhi).
//
// Stats (per-frame counters) answer "what happened in THIS frame"; the trace
// answers "what has been happening" - it is never cleared by a flush, so a
// regression can be diagnosed after the fact
// (docs/ui/11-rhi-architecture.md section 7B / RHI-D22).
//
// Bounded, lock-free, zero allocation per record: same discipline as the
// event system's CtTrace.
//
// Part of the CRISP project. Pure C++17, zero Qt/Win32 dependency.

#include <atomic>
#include <cstddef>
#include <cstdint>

namespace crisp::rhi {

/// Closed phase enum: one per observable transition (no int magic).
enum class CtRhiPhase : std::uint8_t {
    kFrameBegin = 0,
    kFrameEnd,
    kBatchFlush,      ///< aux0 = batch index, aux1 = reason
    kAtlasMiss,       ///< a glyph was rasterized
    kAtlasFull,       ///< all pages full -> glyph skipped
    kGlyphSkipped,    ///< the rasterizer returned false
    kRasterizerThrew, ///< the exception boundary caught something
    kPresent,         ///< aux1 = blit error
    kPresentFailed,   ///< aux0 = CtRhiError
    kDegraded,        ///< init/resize failed; the backend is inert
    kSurfaceResized,
    kResourceCreated,
};

struct CtRhiTraceRecord {
    CtRhiPhase phase = CtRhiPhase::kFrameBegin;
    std::uint64_t frameSeq = 0;
    std::uint32_t aux0 = 0; ///< phase-specific
    std::uint32_t aux1 = 0; ///< phase-specific
};

/// Fixed-capacity ring: oldest records are overwritten, never allocated.
class CtRhiTrace {
public:
    static constexpr std::size_t kCapacity = 256; ///< power of two

    /// Append one record (UI thread only; no locks, no allocation).
    void record(CtRhiPhase phase, std::uint64_t frameSeq,
                std::uint32_t aux0 = 0, std::uint32_t aux1 = 0) noexcept {
        const std::size_t slot = m_head % kCapacity;
        m_records[slot] = CtRhiTraceRecord{phase, frameSeq, aux0, aux1};
        ++m_head;
    }

    /// Copy the retained records, oldest first. Returns the count copied.
    std::size_t copyOut(CtRhiTraceRecord* out,
                        std::size_t capacity) const noexcept {
        const std::size_t total = size();
        const std::size_t n = total < capacity ? total : capacity;
        // Skip the oldest records when the caller's buffer is smaller.
        const std::size_t skip = total - n;
        for (std::size_t i = 0; i < n; ++i) {
            const std::size_t idx =
                (m_head - total + skip + i) % kCapacity;
            out[i] = m_records[idx];
        }
        return n;
    }

    /// Records currently retained (saturates at kCapacity).
    std::size_t size() const noexcept {
        return m_head < kCapacity ? static_cast<std::size_t>(m_head)
                                  : kCapacity;
    }

    /// Drop everything (tests call this for a clean baseline; the backend
    /// itself NEVER clears the ring - it is a cross-frame timeline).
    void clear() noexcept { m_head = 0; }

private:
    CtRhiTraceRecord m_records[kCapacity]{};
    std::size_t m_head = 0; ///< total records ever written (monotonic)
};

} // namespace crisp::rhi
