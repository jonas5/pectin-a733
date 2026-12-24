// SPDX-License-Identifier: MIT
#pragma once
#include "timing_program.hpp"
#include "progressive_timing.hpp"

namespace pectin::raster_image {
using timing_program::Image;
using timing_program::Request;

inline constexpr auto contract = [] {
    using enum timing_program::Source;
    constexpr auto project = timing_program::Mode::low_bits;
    return timing_program::Layout<4>{{
        {hactive,      0,  0, 14, project},
        {hfront,       0, 16, 13, project},
        {hsync,        1,  0, 11, project},
        {hremaining,   1, 16, 11, project},
    }};
}();
static_assert(timing_program::valid(contract));
static_assert((progressive_timing::polarities(true, true) & 0xffff3fffu) == 0);

// Both the PixelValve and HDMI encoder must fit the vertical blanking counts.
[[nodiscard, gnu::always_inline]] constexpr bool fits_vertical(raster_request::Axis v) noexcept {
    const auto back = raster_request::remaining(v);
    return v.sync > 0 && v.sync <= 31 && back > 0 && back <= 511;
}

[[nodiscard]] constexpr bool prepare(Request request, uint64_t base,
                                     uint32_t line_bytes, Image& image) noexcept {
    if (!fits_vertical(request.v)) return false;
    Image draft{};
    if (!timing_program::prepare<contract>(request, base, line_bytes, draft))
        return false;
    progressive_timing::Pair field{};
    if (!progressive_timing::encode(draft.counts, field)) return false;
    draft.x1 |= progressive_timing::polarities(request.hpositive, request.vpositive);
    draft.y1 = field.first;
    draft.y2 = draft.y2alt = field.second;
    image = draft;
    return true;
}
} // namespace pectin::raster_image
