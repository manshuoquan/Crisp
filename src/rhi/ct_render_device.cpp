// ct_render_device.cpp - format helpers shared by all RHI backends (RHI7).
//
// Pure C++17: no platform headers, no Qt, no allocation.

#include "ct_render_device.h"

#include <algorithm>
#include <cmath>

namespace crisp::rhi {
namespace {

std::uint8_t clampByte(double value) noexcept {
    if (value <= 0.0)
        return 0;
    if (value >= 255.0)
        return 255;
    return static_cast<std::uint8_t>(value + 0.5);
}

} // namespace

// IEC 61966-2-1 transfer thresholds: 0.0031308 linear / 0.04045 encoded.
std::uint8_t linearToSrgb8(std::uint8_t linear) noexcept {
    const double x = static_cast<double>(linear) / 255.0;
    if (x <= 0.0031308)
        return clampByte(12.92 * x * 255.0);
    return clampByte((1.055 * std::pow(x, 1.0 / 2.4) - 0.055) * 255.0);
}

std::uint8_t srgbToLinear8(std::uint8_t srgb) noexcept {
    const double x = static_cast<double>(srgb) / 255.0;
    if (x <= 0.04045)
        return clampByte(x / 12.92 * 255.0);
    return clampByte(std::pow((x + 0.055) / 1.055, 2.4) * 255.0);
}

std::uint32_t encodePremultiplied(std::uint32_t rgba) noexcept {
    const std::uint32_t r = rgba & 0xFFu;
    const std::uint32_t g = (rgba >> 8) & 0xFFu;
    const std::uint32_t b = (rgba >> 16) & 0xFFu;
    const std::uint32_t a = (rgba >> 24) & 0xFFu;
    if (a == 0)
        return 0;

    const auto unpremultiply = [a](std::uint32_t c) noexcept {
        const std::uint32_t scaled = c * 255u + (a >> 1);
        return std::min(scaled / a, 255u);
    };
    const auto repremultiply = [a](std::uint8_t encoded) noexcept {
        const std::uint32_t scaled =
            static_cast<std::uint32_t>(encoded) * a + 127u;
        return static_cast<std::uint8_t>(std::min(scaled / 255u, 255u));
    };

    const std::uint8_t er = repremultiply(linearToSrgb8(
        static_cast<std::uint8_t>(unpremultiply(r))));
    const std::uint8_t eg = repremultiply(linearToSrgb8(
        static_cast<std::uint8_t>(unpremultiply(g))));
    const std::uint8_t eb = repremultiply(linearToSrgb8(
        static_cast<std::uint8_t>(unpremultiply(b))));

    return (a << 24) | (static_cast<std::uint32_t>(eb) << 16) |
           (static_cast<std::uint32_t>(eg) << 8) | er;
}

} // namespace crisp::rhi
