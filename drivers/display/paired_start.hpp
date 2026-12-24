// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::paired_start {

enum class Result : uint8_t { rejected, uncertain, complete };

// The caller holds both resources exclusively. Failures leave prior effects intact.
template<class Stop, class Apply, class Start>
[[nodiscard]] Result run(bool prepared, Stop&& stop, Apply&& apply, Start&& start) noexcept {
    if (!prepared)
        return Result::rejected;
    if (!stop(1u) || !stop(0u) || !apply() || !start(0u) || !start(1u))
        return Result::uncertain;
    return Result::complete;
}

} // namespace pectin::paired_start
