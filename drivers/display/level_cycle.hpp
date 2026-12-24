// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin {

enum class ActiveLevel { low, high };

// Requires an exclusively owned, stable R/W word and ordered, synchronous
// operations. An initially asserted bit is held and then released.
[[nodiscard]] constexpr bool level_cycle(const auto& region, uint32_t offset, uint32_t bit,
                               ActiveLevel active, uint32_t hold_us, auto&& delay) noexcept {
    if (bit >= 32 || hold_us == 0 ||
        (active != ActiveLevel::low && active != ActiveLevel::high) || !region.valid())
        return false;

    const uint32_t mask = uint32_t{1} << bit;
    const uint32_t word = region.rd32(offset);
    const uint32_t low = word & ~mask;
    const uint32_t high = word | mask;
    region.wr32(offset, active == ActiveLevel::high ? high : low);
    delay(hold_us);
    region.wr32(offset, active == ActiveLevel::high ? low : high);
    return true;
}

} // namespace pectin
