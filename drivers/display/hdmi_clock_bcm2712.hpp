#pragma once

#include "raster_clock.hpp"

namespace pectin::hdmi_phy {
inline constexpr uint32_t reference = 0x2036;
inline constexpr uint32_t post = 9;
} // namespace pectin::hdmi_phy

namespace pectin::hdmi_clock {

// The rate manager uses a Q9.22 multiplier. Keep the programming window
// and the audio clock decoder on the same reference and divider scale.
struct ClockPolicy {
    uint32_t reference_hz = 54'000'000;
    uint32_t scale = 1u << 22;
    uint32_t count_mask = 0x7fffffffu;
    uint32_t count_tag = 1u << 31;
    uint32_t divider_bias = 1u << 10;
    uint32_t stride = 5;
    uint32_t min_index = 2, max_index = 47;
    uint64_t lower_hz = 4'000'000'000, upper_hz = 6'000'000'000;
    uint32_t min_pixel_hz = 25'000'000, max_pixel_hz = 600'000'000;
};
inline constexpr ClockPolicy policy{};
inline constexpr uint32_t divider_mask = policy.divider_bias - 1;
inline constexpr uint32_t reference_hz = policy.reference_hz;
inline constexpr uint32_t divisor_scale = policy.stride;

constexpr bool valid_divider(uint32_t divider) noexcept {
    return divider != 0 && divider <= divider_mask;
}

constexpr uint32_t decode(uint32_t multiplier, uint32_t divider) noexcept {
    if (!valid_divider(divider)) return 0;
    raster_clock::Rate result{};
    if (!raster_clock::rate(reference_hz, multiplier, divisor_scale * divider, result)) return 0;

    // Allow rounding at the window boundaries only for audio readback.
    constexpr uint64_t allowance_hz = 50;
    if (result.numerator < (policy.lower_hz - allowance_hz) * policy.scale ||
        result.numerator > (policy.upper_hz + allowance_hz) * policy.scale) return 0;
    return result.nearest_hz >= policy.min_pixel_hz && result.nearest_hz <= policy.max_pixel_hz
               ? result.nearest_hz : 0;
}

} // namespace pectin::hdmi_clock
