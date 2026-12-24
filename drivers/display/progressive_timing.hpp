// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

#include "raster_counts.hpp"

namespace pectin::progressive_timing {

[[nodiscard]] constexpr uint32_t polarities(bool horizontal_positive, bool vertical_positive) noexcept {
    // The sync flags share the low half-word with the active width.
    // Mixed polarities follow the Broadcom and VESA E-EDID bit order.
    constexpr uint32_t horizontal = 1u << 14;
    constexpr uint32_t vertical = 1u << 15;
    return (horizontal_positive ? horizontal : 0u) | (vertical_positive ? vertical : 0u);
}

struct Pair {
    uint32_t first;
    uint32_t second;
};

// The caller uses the same pair for both copies of a progressive field.
// The full front porch stays in the valve counts. Board limits apply separately.
[[nodiscard]] constexpr bool encode(raster_counts::Words valve, Pair& output) noexcept {
    const auto v = raster_counts::unpack(valve).vertical;
    // The sync pulse starts at bit 24, above the 16-bit active count.
    constexpr unsigned pulse_shift = 24;
    if (!v.active || !v.sync_width || !v.back_porch ||
        v.sync_width > (UINT32_MAX >> pulse_shift)) {
        return false;
    }

    output = {(uint32_t{v.sync_width} << pulse_shift) | v.active, v.back_porch};
    return true;
}

} // namespace pectin::progressive_timing
