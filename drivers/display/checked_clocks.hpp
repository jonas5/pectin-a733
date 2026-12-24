// SPDX-License-Identifier: MIT
#ifndef PECTIN_CHECKED_CLOCKS_HPP
#define PECTIN_CHECKED_CLOCKS_HPP

#include <stdint.h>

namespace pectin::checked_clocks {

struct Ids { uint32_t first, second, third; };
struct Rates { uint32_t first, second, third; };

enum class Status : uint8_t {
    ready, maximum_failed, zero_maximum, zero_request, above_maximum, below_minimum
};

enum class Operation : uint8_t { none, maximum, validate, rate, enable };
enum class Outcome : uint8_t { rejected, write_failed, invalid_rate, adjusted, complete };

// An attempted write may have taken effect even on failure. Complete means
// exact acknowledgments for all requested writes, with no frequency measurement.
struct Report {
    Outcome outcome;
    Operation operation;
    Status preflight;
    uint8_t attempts;
    uint32_t selector{};  // Meaningful unless operation is none. Zero can be an ID.
    uint32_t requested_hz{};  // For validate and rate.
    uint32_t returned_hz{};   // Only a successful rate reply is retained.
    bool below_minimum{};     // For a positive adjustment.
};

class Prepared {
public:
    [[nodiscard]] constexpr Status status() const noexcept { return status_; }
    [[nodiscard]] constexpr bool ready() const noexcept { return status_ == Status::ready; }

private:
    struct Step { uint32_t selector, hz, minimum; };
    Step steps_[3];
    Status status_{Status::ready};
    Operation stopped_at_{Operation::none};
    uint8_t index_{};

    constexpr Prepared(Ids ids, Rates minimum) noexcept
        : steps_{{ids.first, 0, minimum.first},
                 {ids.second, 0, minimum.second},
                 {ids.third, 0, minimum.third}} {}

    [[nodiscard]] Prepared reject(Status status, Operation operation, uint8_t index) noexcept {
        status_ = status;
        stopped_at_ = operation;
        index_ = index;
        return *this;
    }

    template<class Bus, class Calculate>
    friend Prepared prepare(Ids, Rates, Bus&, Calculate) noexcept;

    template<class Bus>
    friend Report apply(const Prepared&, Bus&) noexcept;
};

// The caller supplies distinct valid IDs, tracks consumers and serializes access.
template<class Bus, class Calculate>
[[nodiscard]] Prepared prepare(Ids ids, Rates minimum, Bus& bus, Calculate calculate) noexcept {
    Prepared plan(ids, minimum);
    uint32_t first_max = 0;
    uint32_t third_max = 0;
    if (!bus.maximum(ids.first, &first_max))
        return plan.reject(Status::maximum_failed, Operation::maximum, 0);
    if (first_max == 0)
        return plan.reject(Status::zero_maximum, Operation::maximum, 0);
    if (!bus.maximum(ids.third, &third_max))
        return plan.reject(Status::maximum_failed, Operation::maximum, 2);
    if (third_max == 0)
        return plan.reject(Status::zero_maximum, Operation::maximum, 2);

    const Rates rates = calculate(first_max, third_max);
    plan.steps_[0].hz = rates.first;
    plan.steps_[1].hz = rates.second;
    plan.steps_[2].hz = rates.third;
    for (uint8_t i = 0; i < 3; ++i) {
        const auto& step = plan.steps_[i];
        if (i != 2 && step.hz == 0)
            return plan.reject(Status::zero_request, Operation::validate, i);
        if ((i == 0 && step.hz > first_max) || (i == 2 && step.hz > third_max))
            return plan.reject(Status::above_maximum, Operation::validate, i);
        if (step.hz < step.minimum)
            return plan.reject(Status::below_minimum, Operation::validate, i);
    }
    return plan;
}

template<class Bus>
[[nodiscard]] Report apply(const Prepared& plan, Bus& bus) noexcept {
    if (!plan.ready()) {
        const auto& step = plan.steps_[plan.index_];
        return {Outcome::rejected, plan.stopped_at_, plan.status(), 0, step.selector, step.hz};
    }

    uint8_t attempts = 0;
    for (const auto& step : plan.steps_) {
        if (step.hz != 0) {
            uint32_t returned = 0;
            ++attempts;
            if (!bus.rate(step.selector, step.hz, &returned))
                return {Outcome::write_failed, Operation::rate, plan.status(), attempts,
                        step.selector, step.hz};
            if (returned == 0)
                return {Outcome::invalid_rate, Operation::rate, plan.status(), attempts,
                        step.selector, step.hz};
            if (returned != step.hz)
                return {Outcome::adjusted, Operation::rate, plan.status(), attempts,
                        step.selector, step.hz, returned, returned < step.minimum};
        }
        ++attempts;
        if (!bus.enable(step.selector))
            return {Outcome::write_failed, Operation::enable, plan.status(), attempts,
                    step.selector};
    }
    return {Outcome::complete, Operation::none, plan.status(), attempts};
}

} // namespace pectin::checked_clocks
#endif
