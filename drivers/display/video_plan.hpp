// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "avi_image.hpp"
#include "detailed_timing.hpp"
#include "hdmi_packets.hpp"
#include "raster_counts.hpp"
#include "raster_request.hpp"
#include "tmds_link.hpp"

namespace pectin::video_plan {

// Progressive RGB8 with separate digital sync, no borders or repetition.
// The caller admits the timing for the specific sink and platform.
struct Timing {
    uint32_t pixel_hz;
    raster_request::Axis horizontal, vertical;
    bool horizontal_positive, vertical_positive;
};

[[nodiscard]] constexpr bool from_edid(const edid::DetailedTiming& d, Timing& out) noexcept {
    if (d.interlaced() || !d.separate_digital_sync() || d.horizontal.border || d.vertical.border)
        return false;
    const auto axis = [](edid::AxisTiming a) noexcept -> raster_request::Axis {
        return {a.active, a.blanking, a.front_porch, a.sync_width};
    };
    out = {d.clock_hz(), axis(d.horizontal), axis(d.vertical),
           d.horizontal_polarity() == edid::Polarity::positive,
           d.vertical_polarity() == edid::Polarity::positive};
    return true;
}

struct Raster {
    uint32_t horizontal_total, vertical_total;
    raster_counts::Words words;
    tmds_link::Link link;
};

// Totals remain in pixels and lines regardless of pixels_per_count.
[[nodiscard]] constexpr bool raster(const Timing& t, uint32_t stride_bytes,
                                    uint32_t pixels_per_count, Raster& out) noexcept {
    const auto h = t.horizontal, v = t.vertical;
    if (!raster_request::fits(h, v, t.pixel_hz, stride_bytes))
        return false;
    const auto ht = raster_request::total(h), vt = raster_request::total(v);
    const auto hb = raster_request::remaining(h), vb = raster_request::remaining(v);
    const auto encoded = raster_counts::encode({
        {h.active, h.front, h.sync, static_cast<uint32_t>(hb)},
        {v.active, v.front, v.sync, static_cast<uint32_t>(vb)}
    }, pixels_per_count);
    const auto link = tmds_link::requirements(t.pixel_hz);
    if (!encoded.ok || link.rate == tmds_link::Rate::invalid)
        return false;
    out = {ht, vt, encoded.value, link};
    return true;
}

// The caller selects all fields for this exact timing. Omission of VIC
// deliberately fails validation, while an explicit zero is representable.
struct AviSelection {
    bool a0;
    uint32_t aspect, r, vic = UINT32_MAX;
};

struct Avi {
    hdmi_packets::AviFrame frame;
    avi_image::Image image;
};

[[nodiscard]] constexpr bool avi(AviSelection s, Avi& out) noexcept {
    Avi result;
    if (!hdmi_packets::avi_frame(s.a0, s.aspect, s.r, s.vic, result.frame) ||
        !avi_image::encode(result.frame.bytes, result.image))
        return false;
    out = result;
    return true;
}

[[nodiscard]] constexpr bool avi(AviSelection s, avi_image::Image& out) noexcept {
    hdmi_packets::AviFrame frame;
    return hdmi_packets::avi_frame(s.a0, s.aspect, s.r, s.vic, frame) &&
           avi_image::encode(frame.bytes, out);
}

struct Surface {
    uint64_t address, accessible_bytes;
    uint32_t stride_bytes;
};

struct AddressBounds {
    uint64_t first, last, alignment; // Inclusive device addresses and base alignment.
};

// Only the visible BGRA footprint, excluding padding after the final row.
// Check timing and count representability separately with raster().
[[nodiscard]] constexpr bool surface(const Timing& t, Surface s, AddressBounds bounds,
                                     uint64_t& visible_bytes) noexcept {
    const uint64_t row = uint64_t{4} * t.horizontal.active;
    if (!row || !t.vertical.active || row > s.stride_bytes)
        return false;
    const uint64_t bytes = (uint64_t{t.vertical.active} - 1) * s.stride_bytes + row;
    if (bytes > s.accessible_bytes || s.address < bounds.first || s.address > bounds.last ||
        bytes - 1 > bounds.last - s.address || !bounds.alignment || s.address % bounds.alignment)
        return false;
    visible_bytes = bytes;
    return true;
}

struct Band {
    uint32_t first_hz, last_hz, id;
};

[[nodiscard]] constexpr bool select_band(uint32_t hz, const Band* bands, size_t count,
                                         uint32_t& id) noexcept {
    if (!bands)
        return false;
    const Band* selected = nullptr;
    for (size_t i = 0; i < count; ++i) {
        const auto& b = bands[i];
        if (b.first_hz > b.last_hz)
            return false;
        if (hz >= b.first_hz && hz <= b.last_hz) {
            if (selected)
                return false;
            selected = &b;
        }
    }
    if (!selected)
        return false;
    id = selected->id;
    return true;
}

struct Plan {
    Timing timing;
    Surface surface;
    uint64_t visible_bytes;
    Raster raster;
    Avi avi;
    uint32_t band;
};

// Reachability, extra fetch padding, lifetime and coherency belong to the caller.
[[nodiscard]] constexpr bool prepare(const Timing& t, Surface s, AddressBounds bounds,
                                     uint32_t pixels_per_count, AviSelection selection,
                                     const Band* bands, size_t count, Plan& out) noexcept {
    Raster geometry;
    uint64_t bytes;
    if (!raster(t, s.stride_bytes, pixels_per_count, geometry) ||
        !surface(t, s, bounds, bytes))
        return false;

    Avi metadata;
    uint32_t band;
    if (!avi(selection, metadata) || !select_band(t.pixel_hz, bands, count, band))
        return false;
    out = {t, s, bytes, geometry, metadata, band};
    return true;
}

} // namespace pectin::video_plan
