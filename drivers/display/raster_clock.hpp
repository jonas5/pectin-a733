// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::raster_clock {

namespace detail {

// Denominator is positive. Compare the remainder with the distance to
// the next integer so rounding cannot overflow by adding half a divisor.
constexpr uint64_t nearest(uint64_t numerator, uint64_t denominator) noexcept {
    const uint64_t remainder = numerator % denominator;
    return numerator / denominator + (remainder >= denominator - remainder);
}

inline constexpr uint64_t scale = uint64_t{1} << 22;
inline constexpr uint64_t max_multiplier = (uint64_t{1} << (9 + 22)) - 1;

} // namespace detail

struct Rate {
    uint64_t numerator;   // Exact Hz = numerator / denominator.
    uint64_t denominator;
    uint32_t nearest_hz;
};

// Evaluate an unsigned Q9.22 count, including zero, with ties upward in Hz.
// Require a positive reference and divisor and a rounded rate that fits.
// On failure leave out unchanged.
[[nodiscard]] constexpr bool rate(uint32_t reference_hz, uint32_t multiplier_q22,
                                  uint32_t divisor, Rate& out) noexcept {
    if (!reference_hz || multiplier_q22 > detail::max_multiplier || !divisor) {
        return false;
    }

    // At most 63 numerator bits and 54 denominator bits.
    const uint64_t numerator = uint64_t{reference_hz} * multiplier_q22;
    const uint64_t denominator = detail::scale * divisor;
    const uint64_t hz = detail::nearest(numerator, denominator);
    if (hz > UINT32_MAX) {
        return false;
    }
    out = {numerator, denominator, static_cast<uint32_t>(hz)};
    return true;
}

} // namespace pectin::raster_clock
