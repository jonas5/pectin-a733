// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::cta_rates {

constexpr uint8_t flag(uint32_t hz) noexcept {
    switch (hz) {
    case 32000:  return 1u << 0;
    case 44100:  return 1u << 1;
    case 48000:  return 1u << 2;
    case 88200:  return 1u << 3;
    case 96000:  return 1u << 4;
    case 176400: return 1u << 5;
    case 192000: return 1u << 6;
    default:     return 0;
    }
}

constexpr bool accepts(uint8_t mask, uint32_t hz) noexcept {
    return (mask & flag(hz)) != 0;
}

} // namespace pectin::cta_rates
