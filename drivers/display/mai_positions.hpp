// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

// BCM2708 MAI fields. Packing an out-of-range value leaves the output unchanged.
namespace pectin::mai {
inline constexpr uint32_t reset = uint32_t{1} << 0;
inline constexpr uint32_t errorf = uint32_t{1} << 1;
inline constexpr uint32_t errore = uint32_t{1} << 2;
inline constexpr uint32_t enable = uint32_t{1} << 3;
inline constexpr uint32_t raw_channel_mask = 0x000000f0u;
inline constexpr uint32_t flush = uint32_t{1} << 9;
inline constexpr uint32_t whole_sample = uint32_t{1} << 12;
inline constexpr uint32_t channel_alignment = uint32_t{1} << 13;
inline constexpr uint32_t dlate = uint32_t{1} << 15;

inline constexpr uint32_t dreq_low_mask = 0x0000003fu;
inline constexpr uint32_t dreq_high_mask = 0x00003f00u;
inline constexpr uint32_t panic_low_mask = 0x003f0000u;
inline constexpr uint32_t panic_high_mask = 0x3f000000u;
inline constexpr uint32_t threshold_mask =
    dreq_low_mask | dreq_high_mask | panic_low_mask | panic_high_mask;

// The input must already use the hardware channel encoding.
[[nodiscard]] constexpr bool pack_raw_channel(uint64_t raw, uint32_t& out) {
    if (raw > 0xfu)
        return false;
    out = static_cast<uint32_t>(raw) << 4;
    return true;
}

[[nodiscard]] constexpr bool pack_thresholds(uint64_t dreq_low, uint64_t dreq_high,
                                             uint64_t panic_low, uint64_t panic_high,
                                             uint32_t& out) {
    if (dreq_low > 0x3fu || dreq_high > 0x3fu || panic_low > 0x3fu || panic_high > 0x3fu)
        return false;
    out = static_cast<uint32_t>(dreq_low | (dreq_high << 8) |
                                (panic_low << 16) | (panic_high << 24));
    return true;
}
} // namespace pectin::mai
