// SPDX-License-Identifier: MIT
#pragma once

#include "bounded_sample.hpp"
#include "word_access.hpp"

namespace pectin::operations {

using bounded_sample::pause_policy;

struct Wait {
    uint32_t attempts, pause_ms;
    pause_policy policy;
};

constexpr bool valid(Wait wait) noexcept {
    return wait.policy == pause_policy::between_attempts ||
           wait.policy == pause_policy::after_each_mismatch;
}

enum class Status { invalid, matched, exhausted, cancelled, complete };

struct Sample {
    uint32_t sample, count;
    Status status;
};

struct Continue {
    constexpr bool operator()() const noexcept { return true; }
};

// The caller checks the mapping and the entire word first. For deadlines pass
// a monotonic continuation predicate. A zero pause requests no sleep.
template<class Keep = Continue>
[[nodiscard, gnu::always_inline]] constexpr Sample observe_word(
    const auto& region, uint32_t offset, uint32_t mask, uint32_t expected, Wait wait,
    auto&& sleep, Keep&& keep = {}) noexcept {
    if (offset % 4 || !valid(Bits{mask, expected}) || !valid(wait)) return {};
    const auto result = bounded_sample::run_while(wait.attempts, wait.policy,
        [&]() noexcept { return region.rd32(offset); },
        [=](uint32_t value) noexcept { return (value & mask) == expected; },
        [&]() noexcept { if (wait.pause_ms) sleep(wait.pause_ms); }, keep);
    using bounded_sample::outcome;
    return {result.sample, result.count, result.status == outcome::matched ? Status::matched :
            result.status == outcome::cancelled ? Status::cancelled : Status::exhausted};
}

template<uint64_t Bytes, uint64_t Offset, uint32_t Mask, class Keep = Continue>
[[nodiscard]] constexpr Sample observe(const auto& region, uint32_t expected, Wait wait,
                                       auto&& sleep, Keep&& keep = {}) noexcept {
    static_assert(fits(Bytes, Offset) && Mask);
    if (!region.valid()) return {};
    return observe_word(region, Offset, Mask, expected, wait, sleep, keep);
}

struct Match { Address at; Bits bits; };

constexpr bool valid(const auto& banks, Match match) noexcept {
    return valid(match.bits) && valid(banks, match.at);
}

template<class Keep = Continue>
[[nodiscard]] constexpr Sample observe(const auto& banks, Match match, Wait wait,
                                       auto&& sleep, Keep&& keep = {}) noexcept {
    if (!valid(banks, match)) return {};
    return observe_word(banks[match.at.bank].region, static_cast<uint32_t>(match.at.offset),
                        match.bits.mask, match.bits.value, wait, sleep, keep);
}

} // namespace pectin::operations
