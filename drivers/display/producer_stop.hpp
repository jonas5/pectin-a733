// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>
#include "bounded_sample.hpp"

namespace pectin::producer_stop {

enum class Status { invalid, request_failed, cancelled, timed_out, clock_failed, retired };

struct Result {
    Status status;
    uint32_t sample, count; // The sample is meaningful only when count is nonzero.
};

// Serialize externally and bind all actions to the specified owned port.
// Cleanup must be safe while the producer is still running. It cannot release
// storage or retire demand. Only retire() may clear this port's rate and request
// a transition for the surviving consumers. A false return there means the
// producer is stopped and the clock transition failed.
[[nodiscard]] constexpr Result stop(uint32_t port, bool owned, uint32_t attempts,
                                    bounded_sample::pause_policy policy,
                                    auto&& request, auto&& observe, auto&& match,
                                    auto&& pause, auto&& keep_going,
                                    auto&& always_cleanup, auto&& retire) noexcept {
    using namespace bounded_sample;
    if (port >= 2 || !owned || !attempts ||
        (policy != pause_policy::between_attempts && policy != pause_policy::after_each_mismatch))
        return {Status::invalid, 0, 0};
    if (!request()) {
        always_cleanup();
        return {Status::request_failed, 0, 0};
    }
    const auto sample = run_while(attempts, policy, observe, match, pause, keep_going);
    always_cleanup();
    const auto status = sample.status == outcome::cancelled ? Status::cancelled
                      : sample.status == outcome::exhausted ? Status::timed_out
                      : retire() ? Status::retired : Status::clock_failed;
    return {status, sample.sample, sample.count};
}

} // namespace pectin::producer_stop
