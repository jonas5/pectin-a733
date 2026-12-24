// SPDX-License-Identifier: MIT
#ifndef PECTIN_STARTUP_REPORT_HPP
#define PECTIN_STARTUP_REPORT_HPP

#include <stdint.h>

namespace pectin::startup_report {

enum class Status { rejected, invalid, expired, incomplete, matched };

// Only a rejected request leaves both scanout buffers untouched.
// A matched status does not establish that the old buffer can be released.
[[nodiscard]] constexpr Status assess(bool started, uint8_t required,
                                      uint8_t observed, uint8_t expired) noexcept {
    if (required == 0 || (observed & required) != observed ||
        (expired & observed) != expired || (!started && observed != 0)) {
        return Status::invalid;
    }
    if (!started) {
        return Status::rejected;
    }
    if (expired != 0) {
        return Status::expired;
    }
    return observed == required ? Status::matched : Status::incomplete;
}

} // namespace pectin::startup_report

#endif
