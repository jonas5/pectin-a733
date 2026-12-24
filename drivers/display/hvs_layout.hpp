// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::hvs_layout {

struct Setup {
    uint32_t global;
    uint32_t priority_0, priority_1;
    uint32_t composite_buffer_0, composite_buffer_1, composite_buffer_2;
};

namespace detail {

// Pack each composite output buffer as upper and lower 16-bit boundaries.
consteval Setup make_setup() noexcept {
    constexpr uint32_t unit = 0x0f00u;
    constexpr uint32_t offset = 0x0010u;
    static_assert(unit <= 0xffffu / 9u);
    constexpr uint32_t high_0 = 9u * unit;
    constexpr uint32_t high_1 = 5u * unit;
    constexpr uint32_t high_2 = unit;
    static_assert(high_0 - high_1 == 0x3c00u && high_1 - high_2 == 0x3c00u);

    static_assert(offset <= high_0 - high_1 && offset <= high_1 - high_2);
    constexpr uint32_t low_0 = high_1 + offset;
    constexpr uint32_t low_1 = high_2 + offset;
    constexpr uint32_t low_2 = 0u;
    static_assert(high_0 - low_0 == 0x3bf0u);
    static_assert(high_1 - low_1 == 0x3bf0u);
    static_assert(high_2 - low_2 == 0x0f00u);

    return {
        .global = 0x802000f0u,
        .priority_0 = 0xffffffffu,
        .priority_1 = 0xffffffffu,
        .composite_buffer_0 = (high_0 << 16u) | low_0,
        .composite_buffer_1 = (high_1 << 16u) | low_1,
        .composite_buffer_2 = (high_2 << 16u) | low_2,
    };
}

} // namespace detail

inline constexpr Setup setup = detail::make_setup();
static_assert(setup.composite_buffer_0 == 0x87004b10u);
static_assert(setup.composite_buffer_1 == 0x4b000f10u);
static_assert(setup.composite_buffer_2 == 0x0f000000u);

// Byte offsets from the HVS aperture for channels 0 through 2.
struct Channel {
    uint32_t control0, control1, head, buffer, status, active;
};

// C0 control1 and D0 buffer positions are inferred from the other revision.
[[nodiscard]] constexpr Channel channel(bool later, uint32_t index) noexcept {
    const uint32_t first = later ? 0x100u : 0x30u;
    const uint32_t stride = (later ? 0x140u : 0x50u) - first;
    const uint32_t control = first + index * stride;
    const uint32_t head = (later ? 0x110u : 0x3cu) + index * stride;
    return {
        .control0 = control,
        .control1 = control + 4u,
        .head = head,
        .buffer = head + 4u,
        .status = head + 8u,
        .active = head + 12u,
    };
}

static_assert(channel(false, 0).control0 == 0x30u && channel(false, 1).control0 == 0x50u);
static_assert(channel(false, 0).head == 0x3cu && channel(false, 1).head == 0x5cu);
static_assert(channel(false, 0).buffer == 0x40u && channel(false, 1).buffer == 0x60u &&
              channel(false, 2).buffer == 0x80u);
static_assert(channel(false, 0).status == 0x44u && channel(false, 1).status == 0x64u);
static_assert(channel(false, 0).active == 0x48u && channel(false, 1).active == 0x68u);

static_assert(channel(true, 0).control0 == 0x100u && channel(true, 1).control0 == 0x140u &&
              channel(true, 2).control0 == 0x180u);
static_assert(channel(true, 0).control1 == 0x104u);
static_assert(channel(true, 0).head == 0x110u && channel(true, 1).head == 0x150u &&
              channel(true, 2).head == 0x190u);
static_assert(channel(true, 0).status == 0x118u && channel(true, 1).status == 0x158u);
static_assert(channel(true, 0).active == 0x11cu && channel(true, 1).active == 0x15cu &&
              channel(true, 2).active == 0x19cu);

inline constexpr uint32_t list_base_bytes = 0x4000;
static_assert(list_base_bytes + 32u * 4u == 0x4080u);

} // namespace pectin::hvs_layout
