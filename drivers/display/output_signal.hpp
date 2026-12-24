// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>
#include "vc_mailbox.hpp"
#include "board_timing.hpp"
#include "core_positions.hpp"
#include "native_plan.hpp"

namespace pectin::hdmi_kms::calc {

using Timing = mbox::EdidTiming;

// BCM2712 data and clock drive settings in ascending pixel-clock order.
struct LaneDrive { uint32_t data, clock; };
inline constexpr LaneDrive kLaneProfiles[] = {
    {0x80828700u, 0x80828700u},
    {0xc0870000u, 0xc0870800u},
    {0x848f8700u, 0x849f8f00u},
};
using AviLocation = packet::Slot<2, 2>;

[[nodiscard]] constexpr raster_image::Request raster_input(const Timing& t) noexcept {
    return {
        .h = {t.width, t.h_blank, t.h_fp, t.h_sw},
        .v = {t.height, t.v_blank, t.v_fp, t.v_sw},
        .hpositive = (t.flags & mbox::kEdidFlagHPos) != 0,
        .vpositive = (t.flags & mbox::kEdidFlagVPos) != 0,
        .hz = t.pclk_hz,
    };
}

} // namespace pectin::hdmi_kms::calc

namespace pectin::board_signal {

[[nodiscard]] constexpr bool metadata(uint16_t width, uint16_t height, uint8_t vic,
                                      avi_image::Image& output) noexcept {
    using native_plan::Aspect;
    const auto shape = native_plan::aspect(width, height, true);
    const uint32_t picture = shape == Aspect::ratio_4_3 ? 1u :
                             shape == Aspect::ratio_16_9 ? 2u : 0u;
    // Keep A0 clear and R at 8. AVI version 2 has a seven-bit VIC.
    return video_plan::avi({false, picture, 8, vic <= 127 ? vic : 0u}, output);
}

[[nodiscard]] constexpr bool high_requested(uint32_t hz, bool capable) noexcept {
    return capable && tmds_link::requirements(hz).rate == tmds_link::Rate::high;
}

[[nodiscard]] constexpr uint32_t startup(uint32_t old, bool horizontal_positive,
                                         bool vertical_positive) noexcept {
    constexpr uint32_t required = video::enable | video::ufen | video::frame_counter_reset |
                                  video::clear_rgb | (uint32_t{1} << 16);
    // The board sets a polarity bit for a negative sync pulse.
    const uint32_t retained = old & ~(video::h_polarity | video::v_polarity);
    return retained | required | (horizontal_positive ? 0u : video::h_polarity) |
           (vertical_positive ? 0u : video::v_polarity);
}

} // namespace pectin::board_signal
