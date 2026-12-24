// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::opaque_plane {

struct Header {
    uint32_t command;
    uint32_t alpha;
};

constexpr Header primary(bool later) noexcept
{
    // D0 moves the blend mode from word 2 to word 0.
    constexpr Header c0{0x6000c007u, 0x4000fff0u};
    constexpr Header d0{0x600cc007u, 0x0000fff0u};
    const Header firmware = later ? d0 : c0;

    constexpr uint32_t span_bits = 0x3fu << 24;
    constexpr uint32_t span = 8u + 1u; // Plane words followed by the terminal.
    return {
        (firmware.command & ~span_bits) | (span << 24),
        firmware.alpha,
    };
}

// Divide the 1024 prefetch units equally between the two primaries and
// two cursors. Keep the existing cursor IDs and assign distinct primary IDs.
// The caller supplies HDMI port 0 or 1 and adds DMA bits 32 through 39 in the low byte.
constexpr uint32_t prefetch(bool cursor, unsigned port) noexcept
{
    constexpr uint32_t share = 1024u / 4u;
    const uint32_t slot = (cursor ? 2u : 0u) + port;
    const uint32_t id = cursor ? 15u - port : 1u + port;
    return ((slot * share) << 16) | (id << 10);
}

} // namespace pectin::opaque_plane
