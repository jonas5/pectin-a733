// SPDX-License-Identifier: MIT
#pragma once
// The framebuffer owner validates the backing allocation before mode setup.
#include "output_signal.hpp"
#include "board_planes.hpp"
#include "board_clock.hpp"

namespace pectin::board_mode {
struct Request {
    raster_image::Request raster;
    uint64_t address;
    uint32_t stride, port, slot, context, profiles;
    uint8_t vic;
    bool later, hdmi, capable;
};

struct Values {
    raster_image::Image image;
    avi_image::Image frame;
    transmit_values::Plan plan;
    scanout_image::Image plane;
    scanout_image::Channel channel;
    uint32_t slot;
    bool high;
};

[[nodiscard, gnu::always_inline]] constexpr bool prepare(const Request& input, Values& out) noexcept {
    using native_plan::Stage;
    return native_plan::stage(input, out,
        [](const Request& r, Values& draft) noexcept {
            if (r.port >= 2u) return Stage::port;
            return raster_image::prepare(r.raster, r.address, r.stride, draft.image)
                ? Stage::ok : Stage::raster;
        },
        [](const Request& r, Values& draft) noexcept {
            if (r.hdmi && !board_signal::metadata(r.raster.h.active, r.raster.v.active,
                                                   r.vic, draft.frame)) return Stage::unsupported;
            draft.high = board_signal::high_requested(r.raster.hz, r.capable);
            return Stage::ok;
        },
        [](const Request& r, Values& draft) noexcept {
            draft.plan = transmit_values::make_plan(r.raster.hz);
            return draft.plan.divider && draft.plan.profile < r.profiles ? Stage::ok : Stage::phy;
        },
        [](const Request& r, Values& draft) noexcept {
            draft.channel = scanout_image::channel(r.later, r.port);
            draft.slot = r.slot % scanout_image::capacity;
            return scanout_image::compose(r.later, r.port, r.raster.h.active, r.raster.v.active,
                r.address, r.stride, r.context, draft.plane) ? Stage::ok : Stage::plane;
        }) == Stage::ok;
}
} // namespace pectin::board_mode
