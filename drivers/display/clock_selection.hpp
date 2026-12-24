// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "clock_window.hpp"

namespace pectin::clock_selection {

using clock_window::Endpoint;
enum class Outcome : uint8_t { invalid, empty, nonempty, overflow };

struct FloorWindow {
    uint64_t reference_hz, target_hz, factor, scale;
    uint64_t min_d, max_d, min_count, max_count;
    clock_window::Bound lower, upper; // Ideal internal target_hz * factor * d, in Hz.
};

struct FloorPolicy {
    uint64_t reference_hz, factor, scale;
    uint64_t min_d, max_d, min_count, max_count;
    clock_window::Bound lower, upper; // Same ideal internal Hz bounds as FloorWindow.
};

struct FloorResult {
    Outcome outcome;
    uint64_t first, last, d; // Admissible indices and their lower median.
    uint64_t divisor, count; // factor * d and the quantized multiplier times scale.
};

namespace detail {

constexpr bool valid(Endpoint endpoint) noexcept {
    return endpoint == Endpoint::open || endpoint == Endpoint::closed;
}

struct Limits {
    Outcome outcome;
    clock_window::Bound lower, upper;
};

// Intersect the exact count constraints with the Hz bounds before taking
// the median. Preserve an open endpoint when the two constraints coincide.
constexpr Limits prepare(FloorPolicy p) noexcept {
    if (!p.reference_hz || !p.factor || !p.scale || !p.min_d || p.min_d > p.max_d ||
        !p.min_count || p.min_count > p.max_count || p.lower.value > p.upper.value ||
        !valid(p.lower.endpoint) || !valid(p.upper.endpoint)) {
        return {Outcome::invalid, {}, {}};
    }
    if (p.max_count > UINT64_MAX / p.reference_hz) {
        return {Outcome::overflow, {}, {}};
    }
    const auto lo = 1 + (p.min_count * p.reference_hz - 1) / p.scale;
    const auto hi = p.max_count * p.reference_hz / p.scale;
    if (p.lower.value < lo) p.lower = {lo, Endpoint::closed};
    if (p.upper.value > hi) p.upper = {hi, Endpoint::closed};
    return {p.lower.value > p.upper.value ? Outcome::empty : Outcome::nonempty,
            p.lower, p.upper};
}

constexpr FloorResult finish(const FloorPolicy& p, uint64_t target_hz,
                             clock_window::Result window) noexcept {
    if (window.outcome != clock_window::Outcome::nonempty) {
        return {Outcome::empty, 0, 0, 0, 0, 0};
    }
    // Positive factors and target_hz * factor * d * scale <= max_count * R.
    const auto divisor = p.factor * window.first_center;
    return {Outcome::nonempty, window.first, window.last, window.first_center,
            divisor, target_hz * divisor * p.scale / p.reference_hz};
}

} // namespace detail

// Integer frequencies, consecutive indices and ideal bounds only.
[[nodiscard]] constexpr FloorResult select_floor(FloorWindow q) noexcept {
    const FloorPolicy p{q.reference_hz, q.factor, q.scale, q.min_d, q.max_d,
                        q.min_count, q.max_count, q.lower, q.upper};
    if (!q.target_hz) return {Outcome::invalid, 0, 0, 0, 0, 0};
    const auto limits = detail::prepare(p);
    if (limits.outcome != Outcome::nonempty) return {limits.outcome, 0, 0, 0, 0, 0};
    return detail::finish(p, q.target_hz, clock_window::solve(
        q.target_hz, p.factor, p.min_d, p.max_d, limits.lower, limits.upper));
}

template<FloorPolicy P>
[[nodiscard]] constexpr FloorResult select_floor(uint64_t target_hz) noexcept {
    constexpr auto limits = detail::prepare(P);
    if (!target_hz) return {Outcome::invalid, 0, 0, 0, 0, 0};
    if constexpr (limits.outcome != Outcome::nonempty) return {limits.outcome, 0, 0, 0, 0, 0};
    return detail::finish(P, target_hz, clock_window::solve(
        target_hz, P.factor, P.min_d, P.max_d, limits.lower, limits.upper));
}

} // namespace pectin::clock_selection
