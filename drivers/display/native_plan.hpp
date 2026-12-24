// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "video_plan.hpp"

namespace pectin::native_plan {

using video_plan::AddressBounds;
using video_plan::Avi;
using video_plan::AviSelection;
using video_plan::Raster;
using video_plan::Surface;
using video_plan::Timing;

enum class Transport : uint8_t { unknown, hdmi, dvi };
enum class Aspect : uint8_t { unspecified, ratio_4_3, ratio_16_9 };
enum class Stage : uint8_t {
    ok, port, unsupported, admission, geometry, surface, link, metadata,
    raster, phy, plane, path, compatibility
};

// Use the visible dimensions, excluding blanking.
[[nodiscard]] constexpr Aspect aspect(uint32_t width, uint32_t height, bool square_pixels) noexcept {
    if (!square_pixels || !width || !height)
        return Aspect::unspecified;
    if (uint64_t{width} * 3 == uint64_t{height} * 4)
        return Aspect::ratio_4_3;
    if (uint64_t{width} * 9 == uint64_t{height} * 16)
        return Aspect::ratio_16_9;
    return Aspect::unspecified;
}

[[nodiscard]] constexpr bool same_timing(const Timing& a, const Timing& b) noexcept {
    const auto same = [](raster_request::Axis x, raster_request::Axis y) noexcept {
        return x.active == y.active && x.blanking == y.blanking &&
               x.front == y.front && x.sync == y.sync;
    };
    return a.pixel_hz == b.pixel_hz && same(a.horizontal, b.horizontal) &&
           same(a.vertical, b.vertical) && a.horizontal_positive == b.horizontal_positive &&
           a.vertical_positive == b.vertical_positive;
}

struct AviChoice {
    Timing timing;
    AviSelection selection;
};

struct Metadata {
    bool present;
    Avi avi;
};

// The caller selects a0, aspect, r and VIC for this exact timing.
[[nodiscard]] constexpr bool metadata(Transport transport, const Timing& timing,
                                      const AviChoice* choice, Metadata& out) noexcept {
    if (transport == Transport::dvi && !choice) {
        out = {};
        return true;
    }
    if (transport != Transport::hdmi || !choice || !same_timing(timing, choice->timing) ||
        !video_plan::avi(choice->selection, out.avi))
        return false;
    out.present = true;
    return true;
}

// A rate classification alone does not establish sink or platform support.
struct Admission {
    uint32_t port;
    Transport transport;
    Timing timing;
    bool mode_allowed;
    tmds_link::Rate rate;
    bool rate_allowed;
    bool scrambling, ratio_1_40, scdc;
};

struct Request {
    uint32_t port;
    Transport transport;
    Timing timing;
    Surface surface;
    AddressBounds bounds;
    uint32_t pixels_per_count;
    Admission admission;
    const tmds_link::Link* claimed_link = nullptr;
    const AviChoice* avi = nullptr;
};

struct Context {
    uint32_t port;
    Transport transport;
    Timing timing;
    Surface surface;
    uint32_t pixels_per_count;
    uint64_t visible_bytes;
    Raster raster;
    Metadata metadata;
};

[[nodiscard]] constexpr bool same_link(const tmds_link::Link& a, const tmds_link::Link& b) noexcept {
    return a.rate == b.rate && a.bits_per_second_per_lane == b.bits_per_second_per_lane &&
           a.cable_clock_quarter_hz == b.cable_clock_quarter_hz && a.config_bits == b.config_bits;
}

[[nodiscard]] constexpr Stage validate(const Request& r, Context& out) noexcept {
    const auto& a = r.admission;
    if (r.port >= 2)
        return Stage::port;
    if ((r.transport != Transport::hdmi && r.transport != Transport::dvi) ||
        a.transport != r.transport)
        return Stage::unsupported;
    if (!a.mode_allowed || a.port != r.port || !same_timing(r.timing, a.timing))
        return Stage::admission;

    Raster raster;
    uint64_t bytes;
    if (!video_plan::raster(r.timing, r.surface.stride_bytes, r.pixels_per_count, raster))
        return Stage::geometry;
    if (!video_plan::surface(r.timing, r.surface, r.bounds, bytes))
        return Stage::surface;

    // The link uses the full pixel clock even when the valve counts pixel pairs.
    const auto& link = raster.link;
    if (!a.rate_allowed || a.rate != link.rate ||
        (r.claimed_link && !same_link(*r.claimed_link, link)))
        return Stage::link;
    if (r.transport == Transport::dvi && link.rate != tmds_link::Rate::ordinary)
        return Stage::unsupported;
    if (link.rate == tmds_link::Rate::high && !(a.scrambling && a.ratio_1_40 && a.scdc))
        return Stage::link;

    Metadata data;
    if (!metadata(r.transport, r.timing, r.avi, data))
        return Stage::metadata;
    out = {r.port, r.transport, r.timing, r.surface, r.pixels_per_count, bytes, raster, data};
    return Stage::ok;
}

// Publish the plan only if every stage succeeds. Builders must not retain scratch references.
template<class Input, class Result, class... Build>
[[gnu::always_inline, nodiscard]] constexpr Stage stage(const Input& request, Result& out,
                                                       Build&&... build) noexcept {
    static_assert(sizeof...(Build) > 0);
    Result scratch{};
    static_assert(noexcept(Result{}) && noexcept(out = scratch));
    static_assert((noexcept(build(request, scratch)) && ...));
    Stage status;
    if (((status = build(request, scratch), status == Stage::ok) && ...))
        out = scratch;
    return status;
}

// Inclusive word indices for an identity-encoded descriptor target.
struct Window {
    uint32_t first_word, last_word;
};

template<size_t N>
struct Plane {
    uint32_t target;
    size_t count;
    uint32_t words[N];
};

template<class T>
struct Path {
    uint32_t port = UINT32_MAX;
    T value;
};

// R, P and T are fixed-size, self-contained, nonthrowing platform values.
template<class R, class P, size_t N, class T>
struct Plan {
    Context context;
    R raster;
    P phy;
    Plane<N> plane;
    Path<T> path;
};

// Validation callbacks must be pure. Recheck ownership and attachment before programming.
template<class Builders, class R, class P, size_t N, class T>
[[nodiscard]] constexpr Stage prepare(const Request& request, Window window, Builders& builders,
                                      Plan<R, P, N, T>& out) noexcept {
    using Result = Plan<R, P, N, T>;
    return stage(request, out, [](const Request& r, Result& s) noexcept {
        return validate(r, s.context);
    }, [&](const Request&, Result& s) noexcept {
        const Result& v = s;
        const Context& c = v.context;
        const auto& p = v.plane;
        static_assert(noexcept(builders.raster(c, s.raster)) && noexcept(builders.phy(c, s.phy)) &&
                      noexcept(builders.plane(c, s.plane)) &&
                      noexcept(builders.path(c, v.raster, v.phy, p, s.path)) &&
                      noexcept(builders.compatible(v)));

        if (!builders.raster(c, s.raster)) return Stage::raster;
        if (!builders.phy(c, s.phy)) return Stage::phy;
        if (!builders.plane(c, s.plane) || !p.count || p.count > N ||
            p.target < window.first_word || p.target > window.last_word ||
            p.count - 1 > window.last_word - p.target)
            return Stage::plane;
        if (!builders.path(c, v.raster, v.phy, p, s.path) || v.path.port != c.port)
            return Stage::path;
        return builders.compatible(v) ? Stage::ok : Stage::compatibility;
    });
}

} // namespace pectin::native_plan
