// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::clock_window {

enum class Endpoint : uint8_t { open, closed };
enum class Outcome : uint8_t { invalid, empty, nonempty };

struct Bound {
    uint64_t value;
    Endpoint endpoint;
};

// Numeric fields are meaningful only for a nonempty window.
struct Result {
    Outcome outcome;
    uint64_t first;
    uint64_t last;
    uint64_t first_center;
    uint64_t last_center;
    uint64_t margin;
};

namespace detail {

constexpr bool valid(Endpoint endpoint) noexcept {
    return endpoint == Endpoint::open || endpoint == Endpoint::closed;
}

struct Quotient {
    uint64_t floor;
    bool exact;
};

// Divide by the mathematical product without ever forming it.
constexpr Quotient divide(uint64_t value, uint64_t target, uint64_t step) noexcept {
    const uint64_t intermediate = value / target;
    return {intermediate / step, value % target == 0 && intermediate % step == 0};
}

} // namespace detail

// Intersect the inclusive index range with the positive indices i for which
// target * step * i lies between the given product bounds.
[[nodiscard]] constexpr Result solve(uint64_t target, uint64_t step,
                                     uint64_t min_index, uint64_t max_index,
                                     Bound lower, Bound upper) noexcept {
    if (target == 0 || step == 0 || min_index > max_index || lower.value > upper.value ||
        !detail::valid(lower.endpoint) || !detail::valid(upper.endpoint)) {
        return {Outcome::invalid, 0, 0, 0, 0, 0};
    }

    constexpr Result empty{Outcome::empty, 0, 0, 0, 0, 0};
    const auto low = detail::divide(lower.value, target, step);
    const auto high = detail::divide(upper.value, target, step);

    uint64_t first = low.floor;
    if (lower.endpoint == Endpoint::open || !low.exact) {
        if (first == UINT64_MAX) {
            return empty;
        }
        ++first;
    }

    uint64_t last = high.floor;
    if (upper.endpoint == Endpoint::open && high.exact) {
        if (last == 0) {
            return empty;
        }
        --last;
    }

    if (first < min_index) {
        first = min_index;
    }
    if (first == 0) {
        first = 1;
    }
    if (last > max_index) {
        last = max_index;
    }
    if (first > last) {
        return empty;
    }

    const uint64_t margin = (last - first) / 2;
    return {Outcome::nonempty, first, last, first + margin, last - margin, margin};
}

} // namespace pectin::clock_window
