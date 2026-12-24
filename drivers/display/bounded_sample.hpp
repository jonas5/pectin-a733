// SPDX-License-Identifier: MIT
#ifndef BOUNDED_SAMPLE_HPP
#define BOUNDED_SAMPLE_HPP

#include <stdint.h>

namespace bounded_sample {

enum class pause_policy { between_attempts, after_each_mismatch };

struct result {
    uint32_t sample;
    uint32_t count;
    bool matched;
};

enum class outcome { matched, exhausted, cancelled };

struct sampling_result {
    uint32_t sample;
    uint32_t count;
    outcome status;
};

template<class Observe, class Matches, class Pause, class KeepGoing>
constexpr sampling_result run_while(uint32_t budget, pause_policy policy,
                                    Observe&& observe, Matches&& matches,
                                    Pause&& pause, KeepGoing&& keep_going) noexcept {
    uint32_t last = 0;
    uint32_t count = 0;
    // Even at UINT32_MAX, the guard leaves room for the next increment.
    while (count < budget) {
        if (!keep_going()) {
            return {last, count, outcome::cancelled};
        }
        const uint32_t sample = observe();
        const bool matched = matches(sample);
        last = sample;
        ++count;

        // Cancellation takes precedence even when this sample matched.
        if (!keep_going()) {
            return {last, count, outcome::cancelled};
        }
        if (matched) {
            return {last, count, outcome::matched};
        }
        if (count < budget || policy == pause_policy::after_each_mismatch) {
            pause();
        }
    }
    // A final pause is not followed by another continuation check.
    return {last, count, outcome::exhausted};
}

template<class Observe, class Matches, class Pause>
constexpr result run(uint32_t budget, pause_policy policy,
                     Observe&& observe, Matches&& matches, Pause&& pause) noexcept {
    const auto value = bounded_sample::run_while(
        budget, policy, observe, matches, pause, []() noexcept { return true; });
    return {value.sample, value.count, value.status == outcome::matched};
}

} // namespace bounded_sample

#endif
