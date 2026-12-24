// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::raster_request {

// Decoded counts in horizontal pixels or vertical lines. Blanking includes
// the front porch, sync pulse and back porch.
struct Axis {
    uint16_t active;
    uint16_t blanking;
    uint16_t front;
    uint16_t sync;
};

// Both queries are defined even for invalid geometry.
[[nodiscard]] constexpr uint32_t total(Axis axis) {
    return static_cast<uint32_t>(axis.active) + static_cast<uint32_t>(axis.blanking);
}

// A negative back porch indicates a deficit in the blanking interval.
[[nodiscard]] constexpr int32_t remaining(Axis axis) {
    return static_cast<int32_t>(axis.blanking) - static_cast<int32_t>(axis.front)
           - static_cast<int32_t>(axis.sync);
}

// Assumes an unscaled progressive image on a linear 32-bit BGRA surface.
// Either porch may be zero. Any number of padding bytes per row is allowed.
// The caller checks sink support, alignment and backing storage.
[[nodiscard]] constexpr bool fits(Axis horizontal, Axis vertical,
                                  uint32_t pixel_clock_hz, uint32_t stride_bytes) {
    return horizontal.active >= 640 && horizontal.active <= 4096
        && vertical.active >= 480 && vertical.active <= 2160
        && pixel_clock_hz >= 25'000'000 && pixel_clock_hz <= 600'000'000
        && horizontal.sync > 0 && vertical.sync > 0
        && remaining(horizontal) >= 0 && remaining(vertical) >= 0
        && stride_bytes >= static_cast<uint32_t>(horizontal.active) * 4u;
}

} // namespace pectin::raster_request
