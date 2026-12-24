// SPDX-License-Identifier: MIT
#pragma once

#include "level_cycle.hpp"
#include "word_wait.hpp"

namespace pectin::operations {

struct Check { Match match; Wait wait; };
struct Delay { uint32_t us; };
struct Pulse { Address at; uint32_t bit; ActiveLevel level; uint32_t hold_us; };
template<class Condition, class Action>
struct When { Condition condition; Action action; };

struct Progress {
    Status status;
    size_t step; // zero-based failure index, or the number of completed steps
    Sample last;
};

constexpr bool valid(const auto& banks, Check op) noexcept {
    return op.wait.attempts && valid(op.wait) && valid(banks, op.match);
}
constexpr bool valid(const auto&, Delay op) noexcept { return op.us != 0; }
constexpr bool valid(const auto& banks, Pulse op) noexcept {
    return op.bit < 32 && op.hold_us &&
           (op.level == ActiveLevel::high || op.level == ActiveLevel::low) && valid(banks, op.at);
}

namespace detail {

constexpr bool condition(const auto&, bool) noexcept { return true; }
constexpr bool condition(const auto& banks, Match op) noexcept { return valid(banks, op); }

template<class C, class A>
constexpr bool preflight(const auto& banks, const When<C,A>& op) noexcept;

constexpr bool preflight(const auto& banks, const auto& op) noexcept {
    return valid(banks, op);
}

template<class C, class A>
constexpr bool preflight(const auto& banks, const When<C,A>& op) noexcept {
    return condition(banks, op.condition) && preflight(banks, op.action);
}

template<class Banks, class Sleep, class DelayUs, class Keep>
struct Runner {
    const Banks& banks;
    Sleep& sleep;
    DelayUs& delay;
    Keep& keep;
    Sample last{};

    constexpr bool selected(bool choice) const noexcept { return choice; }
    constexpr bool selected(Match match) const noexcept {
        const auto word = banks[match.at.bank].region.rd32(static_cast<uint32_t>(match.at.offset));
        return (word & match.bits.mask) == match.bits.value;
    }

    constexpr bool run(Store op) const noexcept { return write(banks, op); }
    constexpr bool run(Edit op) const noexcept { return write(banks, op); }
    constexpr bool run(Delay op) const noexcept { delay(op.us); return true; }
    constexpr bool run(Pulse op) const noexcept {
        return level_cycle(banks[op.at.bank].region, static_cast<uint32_t>(op.at.offset),
                           op.bit, op.level, op.hold_us, delay);
    }
    constexpr bool run(Check op) noexcept {
        last = observe(banks, op.match, op.wait, sleep, keep);
        return last.status == Status::matched;
    }
    template<class C, class A>
    constexpr bool run(const When<C,A>& op) noexcept {
        return !selected(op.condition) || run(op.action);
    }
};

} // namespace detail

// Supply stable values throughout, including all skipped actions. Continuation
// checks apply to bounded waits. A pulse always runs through release.
template<class... Steps>
    requires (sizeof...(Steps) > 0)
[[nodiscard]] constexpr Progress execute(const auto& banks, auto&& sleep, auto&& delay,
                                          auto&& keep, const Steps&... actions) noexcept {
    size_t step = 0;
    if (!((detail::preflight(banks, actions) && ++step) && ...))
        return {Status::invalid, step, {}};
    detail::Runner runner{banks, sleep, delay, keep, {}};
    step = 0;
    if (!((runner.run(actions) && ++step) && ...))
        return {runner.last.status == Status::matched ? Status::invalid : runner.last.status,
                step, runner.last};
    return {Status::complete, step, runner.last};
}

// A failed final ownership check still counts all completed stores.
template<uint64_t First, uint64_t Second, Address... Targets>
    requires (sizeof...(Targets) > 0)
[[nodiscard]] constexpr Progress write_plan(const auto& first, const auto& second, auto&& current,
                                             const uint32_t (&values)[sizeof...(Targets)]) noexcept {
    static_assert(((Targets.bank < 2 && fits(Targets.bank ? Second : First, Targets.offset)) && ...));
    if (!first.valid() || !second.valid()) return {};
    size_t step = 0;
    constexpr Address targets[] = {Targets...};
    for (Address at : targets) {
        if (!current()) return {Status::cancelled, step, {}};
        const auto offset = static_cast<uint32_t>(at.offset);
        if (at.bank) second.wr32(offset, values[step]);
        else first.wr32(offset, values[step]);
        ++step;
    }
    return {current() ? Status::complete : Status::cancelled, step, {}};
}

struct Strobe { uint32_t retain, idle, active, pairs, gap_us; };

// For an already checked, exclusively owned word, form both levels from
// one snapshot. Unselected bits are cleared. End on active.
[[nodiscard, gnu::always_inline]] constexpr bool strobe_word(
    const auto& region, uint32_t offset, Strobe op, uint32_t& initial, auto&& delay) noexcept {
    if (offset % 4 || !op.pairs || (op.pairs > 1 && !op.gap_us) ||
        op.idle == op.active || (op.retain & (op.idle | op.active))) return false;
    initial = region.rd32(offset);
    const uint32_t base = initial & op.retain;
    for (uint32_t pair = 0; pair < op.pairs; ++pair) {
        if (pair) delay(op.gap_us);
        region.wr32(offset, base | op.idle);
        region.wr32(offset, base | op.active);
    }
    return true;
}

} // namespace pectin::operations
