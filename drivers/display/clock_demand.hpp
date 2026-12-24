// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace pectin::clock_demand {

enum class Aggregate { peak, sum };
enum class Status { invalid, idle, active };

struct Scale {
    uint32_t numerator, denominator;
};

struct Tier {
    uint64_t through; // Inclusive, in caller-defined metric units.
    uint32_t floor_hz;
};

struct Policy {
    Aggregate aggregate;
    Scale one, two;
    uint32_t minimum_hz;
    const Tier* tiers;
    size_t count;
};

struct Result {
    Status status;
    uint32_t peak_hz;
    uint64_t sum_hz;
    uint32_t scaled_hz, limited_scaled_hz; // Including minimum, before tier.
    uint32_t tier_hz;
    uint32_t required_hz, limited_hz;      // Including tier floor.
    bool shortfall;
};

namespace detail {

constexpr bool valid(const Policy& p) noexcept {
    if ((p.aggregate != Aggregate::peak && p.aggregate != Aggregate::sum) ||
        !p.one.numerator || !p.one.denominator || !p.two.numerator ||
        !p.two.denominator || !p.count || !p.tiers)
        return false;
    for (size_t i = 1; i < p.count; ++i)
        if (p.tiers[i - 1].through >= p.tiers[i].through)
            return false;
    return true;
}

// The remainder and both coefficients fit in 32 bits. Only the whole
// quotient product and the final addition can overflow 64 bits.
constexpr bool scale_sum(uint64_t hz, Scale s, uint64_t& out) noexcept {
    const uint64_t whole = hz / s.denominator;
    const uint64_t fraction = hz % s.denominator * s.numerator / s.denominator;
    if (whole > (UINT64_MAX - fraction) / s.numerator)
        return false;
    out = whole * s.numerator + fraction;
    return true;
}

constexpr Result demand(uint32_t a_hz, uint32_t b_hz, Policy p,
                        uint64_t metric, uint32_t cap_hz) noexcept {
    const uint32_t peak = a_hz > b_hz ? a_hz : b_hz;
    if (!peak) {
        Result idle{};
        idle.status = Status::idle;
        return idle;
    }

    size_t i = 0;
    while (i < p.count && metric > p.tiers[i].through)
        ++i;
    if (i == p.count)
        return {};

    const uint64_t sum = uint64_t{a_hz} + b_hz;
    const Scale s = a_hz && b_hz ? p.two : p.one;
    uint64_t hz;
    if (p.aggregate == Aggregate::peak)
        hz = uint64_t{peak} * s.numerator / s.denominator;
    else if (!scale_sum(sum, s, hz))
        return {};
    if (hz > UINT32_MAX)
        return {};

    const uint32_t scaled = hz < p.minimum_hz ? p.minimum_hz : static_cast<uint32_t>(hz);
    const uint32_t tier = p.tiers[i].floor_hz;
    const uint32_t required = scaled > tier ? scaled : tier;
    const uint32_t limit = cap_hz ? cap_hz : UINT32_MAX;
    return {Status::active, peak, sum, scaled, scaled > limit ? limit : scaled,
            tier, required, required > limit ? limit : required, required > limit};
}

} // namespace detail

// A zero cap means uncapped. Idle makes no request to disable a clock.
[[nodiscard]] constexpr Result calculate(uint32_t a_hz, uint32_t b_hz, const Policy& p,
                                         uint64_t metric, uint32_t cap_hz = 0) noexcept {
    return detail::valid(p) ? detail::demand(a_hz, b_hz, p, metric, cap_hz) : Result{};
}

// Constant policy with peak Hz as both the scaled base and tier metric.
template<const Policy& P>
[[nodiscard]] constexpr Result peak(uint32_t a_hz, uint32_t b_hz,
                                    uint32_t cap_hz = 0) noexcept {
    static_assert(P.aggregate == Aggregate::peak && detail::valid(P));
    return detail::demand(a_hz, b_hz, P, a_hz > b_hz ? a_hz : b_hz, cap_hz);
}

} // namespace pectin::clock_demand
