// test_ct_time_anchor.cpp - W-UI1 portable shared time anchor tests.
// No X11/Wayland/Qt dependency; the platform filters are covered by their
// own platform test targets.

#include <chrono>
#include <cstdint>

#include "ui/platform/ct_time_anchor.h"
#include "test_harness.h"

namespace {

using crisp::ui::platform::CtPlatformTimeAnchor;
using crisp::ui::platform::convertPlatformTime;
using crisp::ui::platform::notePlatformTime;
using crisp::ui::platform::setTimeAnchorForTest;

TEST_CASE(time_anchor_first_event_builds_fixed_base)
{
    CtPlatformTimeAnchor anchor;
    notePlatformTime(anchor, 1000u);
    EXPECT_TRUE(anchor.m_anchored);
    EXPECT_EQ(anchor.m_platformMs, static_cast<std::uint32_t>(1000u));
    EXPECT_EQ(anchor.m_lastPlatformMs, static_cast<std::uint32_t>(1000u));
    EXPECT_EQ(anchor.m_epoch, static_cast<std::uint32_t>(0u));

    notePlatformTime(anchor, 1005u);
    EXPECT_TRUE(anchor.m_anchored);
    EXPECT_EQ(anchor.m_platformMs, static_cast<std::uint32_t>(1000u));
    EXPECT_EQ(anchor.m_lastPlatformMs, static_cast<std::uint32_t>(1005u));
    EXPECT_EQ(anchor.m_epoch, static_cast<std::uint32_t>(0u));
}

TEST_CASE(time_anchor_wrap_threshold_is_strict)
{
    CtPlatformTimeAnchor anchor;
    const auto steady = std::chrono::steady_clock::now();
    setTimeAnchorForTest(anchor, steady, 0x9000'0000u);
    EXPECT_TRUE(anchor.m_anchored);

    // Exactly 2^31 behind: no wrap (old <= test used to fire here).
    notePlatformTime(anchor, 0x1000'0000u);
    EXPECT_EQ(anchor.m_epoch, static_cast<std::uint32_t>(0u));
    EXPECT_EQ(anchor.m_lastPlatformMs, static_cast<std::uint32_t>(0x1000'0000u));

    // One millisecond past 2^31 behind: a true wrap.
    setTimeAnchorForTest(anchor, steady, 0x9000'0000u);
    notePlatformTime(anchor, 0x0fff'ffffu);
    EXPECT_EQ(anchor.m_epoch, static_cast<std::uint32_t>(1u));
    EXPECT_EQ(anchor.m_lastPlatformMs, static_cast<std::uint32_t>(0x0fff'ffffu));
}

TEST_CASE(time_anchor_zero_after_wrap_is_written_back_and_jumps_2pow32)
{
    CtPlatformTimeAnchor anchor;
    setTimeAnchorForTest(anchor, std::chrono::steady_clock::now(),
                         0xffff'fffbu);
    notePlatformTime(anchor, 0u); // legal post-wrap timestamp
    EXPECT_EQ(anchor.m_epoch, static_cast<std::uint32_t>(1u));
    EXPECT_EQ(anchor.m_lastPlatformMs, static_cast<std::uint32_t>(0u));

    CtPlatformTimeAnchor naive = anchor;
    naive.m_epoch = 0;
    const auto corrected = convertPlatformTime(anchor, 0u);
    const auto uncorrected = convertPlatformTime(naive, 0u);
    const auto jump = std::chrono::duration_cast<std::chrono::milliseconds>(
        corrected - uncorrected).count();
    EXPECT_EQ(jump, static_cast<std::int64_t>(0x1'0000'0000LL));
}

TEST_CASE(time_anchor_conversion_keeps_delta_from_fixed_base)
{
    CtPlatformTimeAnchor anchor;
    const auto steady = std::chrono::steady_clock::now();
    setTimeAnchorForTest(anchor, steady, 0xffff'fffbu);
    notePlatformTime(anchor, 0u);
    const auto delta = convertPlatformTime(anchor, 5u) - steady;
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        delta).count();
    // Base 0xfffffffb -> wrap to 0 is +5 ms, then to 5 is +5 ms again.
    EXPECT_EQ(ms, static_cast<std::int64_t>(10));
}

} // namespace
