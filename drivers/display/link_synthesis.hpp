// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "clock_selection.hpp"

namespace pectin::link_synthesis {

struct Config {
    clock_selection::FloorPolicy policy;
    uint64_t min_target, max_target; // Inclusive, in Hz.
    bool include_upper_at_max;
    uint64_t nominal_scale;
    uint32_t divider_tag, count_tag;
    uint64_t upper_mode_start; // First target in Hz using upper_mode.
    uint32_t lower_mode, upper_mode;
};

struct Plan {
    uint32_t first, last, divider;
    uint64_t nominal;
    uint32_t count, divider_word, count_word, word_mode, profile;
};

namespace detail {

// Reserve the entire low field required for the largest permitted value.
constexpr bool fits(uint64_t maximum, uint32_t tag) noexcept {
    if (maximum > UINT32_MAX) return false;
    while (maximum) {
        if (tag & 1u) return false;
        maximum >>= 1;
        tag >>= 1;
    }
    return true;
}

template<Config C>
constexpr clock_selection::FloorResult choose(uint64_t target) noexcept {
    if constexpr (C.include_upper_at_max) {
        if (target == C.max_target) {
            constexpr auto inclusive = [] {
                auto p = C.policy;
                p.upper.endpoint = clock_selection::Endpoint::closed;
                return p;
            }();
            return clock_selection::select_floor<inclusive>(C.max_target);
        }
    }
    return clock_selection::select_floor<C.policy>(target);
}

} // namespace detail

template<size_t N>
[[nodiscard]] constexpr bool valid(Config c, const uint64_t (&bands)[N]) noexcept {
    if (!c.min_target || c.min_target > c.max_target || !c.nominal_scale ||
        c.upper_mode_start < c.min_target || c.upper_mode_start > c.max_target ||
        !bands[0] || N - 1 > UINT32_MAX || bands[N - 1] < c.max_target) return false;
    for (size_t i = 1; i < N; ++i)
        if (bands[i - 1] >= bands[i]) return false;

    const auto& p = c.policy;
    if (!detail::fits(p.max_d, c.divider_tag) || !detail::fits(p.max_count, c.count_tag) ||
        (c.include_upper_at_max && p.upper.endpoint != clock_selection::Endpoint::open))
        return false;
    // An empty divider window excludes this target frequency.
    const auto probe = clock_selection::select_floor({
        p.reference_hz, c.min_target, p.factor, p.scale, p.min_d, p.max_d,
        p.min_count, p.max_count, p.lower, p.upper});
    if (probe.outcome == clock_selection::Outcome::invalid ||
        probe.outcome == clock_selection::Outcome::overflow) return false;

    // Each of these independently bounds target * effective divisor.
    // Check by division, even when the unconstrained product would overflow.
    const auto limit = UINT64_MAX / c.nominal_scale;
    return p.upper.value <= limit ||
           (p.upper.value - 1 == limit && !c.include_upper_at_max &&
            p.upper.endpoint == clock_selection::Endpoint::open) ||
           p.max_count * p.reference_hz / p.scale <= limit ||
           c.max_target <= limit / p.factor / p.max_d;
}

// Bands hold inclusive upper target frequencies in ascending order.
// A zero divider indicates that no plan could be composed.
template<Config C, auto& Bands>
[[nodiscard]] constexpr Plan compose(uint64_t target) noexcept {
    static_assert(valid(C, Bands));
    if (target < C.min_target || target > C.max_target) return {};
    const auto result = detail::choose<C>(target);
    if (result.outcome != clock_selection::Outcome::nonempty) return {};
    const auto divider = static_cast<uint32_t>(result.d);
    const auto count = static_cast<uint32_t>(result.count);
    uint32_t profile = 0;
    while (target > Bands[profile]) ++profile;
    return {static_cast<uint32_t>(result.first), static_cast<uint32_t>(result.last),
            divider, target * result.divisor * C.nominal_scale, count,
            C.divider_tag | divider, C.count_tag | count,
            target < C.upper_mode_start ? C.lower_mode : C.upper_mode, profile};
}

} // namespace pectin::link_synthesis
