// SPDX-License-Identifier: MIT
#pragma once
#include "plane_program.hpp"
#include "opaque_plane.hpp"
#include "hvs_layout.hpp"
#include "bcm2712_resources.hpp"

namespace pectin::scanout_image {
inline constexpr uint32_t global_offset = 0x20;
using hvs_layout::list_base_bytes;
using hvs_layout::Channel;
using hvs_layout::channel;
inline constexpr uint32_t capacity = 4096;
using Image = plane_program::Image<10>;

// The priority registers are global, outside the per-channel stride.
constexpr uint32_t priority_offset(bool later) noexcept {
    return later ? 0x38u : 0xb8u;
}

constexpr uint32_t list_position(uint32_t index) noexcept {
    return list_base_bytes + 4 * (index % capacity);
}
constexpr bool fits(uint32_t index) noexcept {
    uint64_t position{};
    return plane_program::list_address<10>(list_base_bytes, capacity, index, position);
}

// Check all three channels against the mapped aperture and the global priority registers.
static_assert([] {
    constexpr uint32_t bytes = bcm2712_resources::hvs.size;
    if (list_position(capacity-1) > bytes-4) return false;
    for (unsigned model = 0; model < 2; ++model) {
        const auto start = channel(model, 0);
        const auto step = channel(model, 1).control0 - start.control0;
        const auto priority = priority_offset(model);
        if (priority > bytes - 8 || start.active - start.control0 + 4 > step)
            return false;
        for (unsigned i = 0; i < 3; ++i) {
            const auto c = channel(model, i);
            uint64_t address{};
            const auto check = [&](uint32_t first, uint32_t actual) {
                return plane_program::channel_address(start.control0, step,
                    first - start.control0, 3, i, address)
                    && actual == address && address <= bytes - 4
                    && (address < priority || address >= priority + 8);
            };
            if (!check(start.control0, c.control0) || !check(start.control1, c.control1) ||
                !check(start.head, c.head) || !check(start.buffer, c.buffer) ||
                !check(start.status, c.status) || !check(start.active, c.active))
                return false;
        }
    }
    return true;
}());

inline constexpr auto marker = plane_geometry::observed_control_bit;
inline constexpr plane_program::Layout<10> descriptor{
    {0, 0, 0, 0, 0, 0, 0, 0, marker, marker},
    marker, 3, 4, 5, 6, 7, 0xff, 0x1ffff,
};
static_assert(((opaque_plane::prefetch(false, 0) | opaque_plane::prefetch(false, 1))
               & descriptor.high_mask) == 0);

[[nodiscard]] constexpr bool compose(bool later, uint32_t port, uint32_t width,
    uint32_t height, uint64_t base, uint32_t stride, uint32_t context, Image& image) noexcept {
    if (port > 1 || !plane_program::project<descriptor>({{width, height}, stride}, context, base, image))
        return false;
    const auto header = opaque_plane::primary(later);
    image.words[0] = header.command;
    image.words[2] = header.alpha;
    image.words[descriptor.high_index] |= opaque_plane::prefetch(false, port);
    return true;
}
} // namespace pectin::scanout_image
