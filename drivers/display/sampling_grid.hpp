// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::sampling_grid {

// T ticks per pixel, G ticks per step increment, P phase units per pixel.
template<uint32_t T, uint32_t G, uint32_t P>
class grid {
    static_assert(T > 0 && T <= 65536);
    static_assert(G > 0 && G <= 65536);
    static_assert(P > 0 && P <= 65536);

    // Input span and output_count * G each fit in 32 unsigned bits.
    // The residual plus one step cannot exceed the input span. Multiplying
    // either signed coordinate numerator by P therefore needs at most 49 bits.
    static constexpr int64_t phase(int64_t twice_ticks) noexcept {
        constexpr int64_t divisor = 2 * int64_t{T};
        const int64_t numerator = twice_ticks * P;
        return numerator / divisor - (numerator % divisor < 0);
    }

    constexpr int64_t advance(uint16_t skip) const noexcept {
        // skip * step_ticks is bounded by the input span.
        return int64_t{skip} * step_ticks * P / T;
    }

public:
    const uint32_t step_ticks;
    const int64_t first_boundary;
    const int64_t first_midpoint;

    // Both counts must be positive. If no positive step fits, all samples
    // coincide at the center of the input.
    constexpr grid(uint16_t input_pixels, uint16_t output_count) noexcept
        : step_ticks((input_pixels * T / (output_count * G)) * G),
          first_boundary(phase(int64_t{input_pixels} * T - output_count * step_ticks - T)),
          first_midpoint(phase(int64_t{input_pixels} * T - output_count * step_ticks - T + step_ticks)) {}

    // skip is cumulative from the original grid and must be < output_count.
    // Each advance starts from the stored, already floored phase coordinate.
    constexpr int64_t boundary(uint16_t skip = 0) const noexcept {
        return first_boundary + advance(skip);
    }

    constexpr int64_t midpoint(uint16_t skip = 0) const noexcept {
        return first_midpoint + advance(skip);
    }
};

} // namespace pectin::sampling_grid
