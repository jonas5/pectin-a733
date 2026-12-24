// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::sample_clock {

enum class Status { exact, invalid_frequency, out_of_range };

struct Result {
    Status status;
    uint32_t numerator;
    uint32_t denominator;
};

// Return the reduced reference/sample divisor within inclusive bounds.
// Only Status::exact denotes a usable fraction. Failures carry two zeros.
[[nodiscard]] constexpr Result divide(int64_t reference, int64_t sample,
                                      uint32_t max_numerator = UINT32_MAX,
                                      uint32_t max_denominator = UINT32_MAX) noexcept {
    if (reference <= 0 || sample <= 0) {
        return {Status::invalid_frequency, 0, 0};
    }

    auto a = reference;
    auto b = sample;
    while (b != 0) {
        const auto remainder = a % b;
        a = b;
        b = remainder;
    }

    // Every exact positive pair is a multiple of this reduced pair.
    const auto numerator = reference / a;
    const auto denominator = sample / a;
    if (numerator > max_numerator || denominator > max_denominator) {
        return {Status::out_of_range, 0, 0};
    }

    return {Status::exact, static_cast<uint32_t>(numerator),
            static_cast<uint32_t>(denominator)};
}

} // namespace pectin::sample_clock
