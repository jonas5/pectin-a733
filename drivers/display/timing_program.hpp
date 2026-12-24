// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "raster_counts.hpp"
#include "raster_request.hpp"

namespace pectin::timing_program {

struct Request {
    raster_request::Axis h, v;
    bool hpositive, vpositive;
    uint32_t hz;
};

struct Image {
    uint32_t x1, x2, y1, y2, y2alt;
    raster_counts::Words counts;

    constexpr bool operator==(const Image&) const = default;
};

enum class Source : unsigned {
    hactive, hfront, hsync, hremaining,
    vactive, vfront, vsync, vremaining,
    hpositive, vpositive, half_total
};

enum class Mode { checked, low_bits };

struct Slice {
    Source source;
    unsigned word;   // 0 through 4 select x1, x2, y1, y2 and y2alt.
    unsigned shift;  // Position of the least significant destination bit.
    unsigned width;
    Mode mode = Mode::checked;
};

template<size_t N>
struct Layout {
    Slice slices[N];
    static constexpr size_t size = N;
};

namespace detail {

constexpr uint32_t mask(unsigned width) {
    return UINT32_MAX >> (32u - width);
}

} // namespace detail

// Sources can be omitted or repeated. Each destination bit has at most one writer.
template<size_t N>
[[nodiscard]] consteval bool valid(const Layout<N>& layout) {
    uint32_t used[5]{};
    for (const Slice& s : layout.slices) {
        if (s.source > Source::half_total || s.word >= 5 ||
            s.shift >= 32 || s.width == 0 || s.width > 32u - s.shift ||
            (s.mode != Mode::checked && s.mode != Mode::low_bits)) {
            return false;
        }
        const uint32_t bits = detail::mask(s.width) << s.shift;
        if ((used[s.word] & bits) != 0) {
            return false;
        }
        used[s.word] |= bits;
    }
    return true;
}

namespace detail {

template<Layout Map, size_t I = 0>
constexpr bool emit(const uint32_t* values, uint32_t* words) {
    constexpr Slice s = Map.slices[I];
    constexpr uint32_t limit = mask(s.width);
    const uint32_t value = values[static_cast<unsigned>(s.source)];
    if constexpr (s.mode == Mode::checked) {
        if (value > limit) {
            return false;
        }
    }
    words[s.word] |= (value & limit) << s.shift;
    if constexpr (I + 1 < Map.size) {
        return emit<Map, I + 1>(values, words);
    }
    return true;
}

} // namespace detail

// Address must be nonzero. The caller validates storage and alignment.
// On failure the entire image, including the unprojected counts, is unchanged.
template<Layout Map>
    requires (valid(Map))
[[nodiscard]] constexpr bool prepare(Request request, uint64_t address, uint32_t stride,
                                     Image& output) {
    const auto h = request.h;
    const auto v = request.v;
    const auto hb = raster_request::remaining(h);
    const auto vb = raster_request::remaining(v);
    if (address == 0 || hb <= 0 || vb <= 0 ||
        !raster_request::fits(h, v, request.hz, stride)) {
        return false;
    }

    const auto hback = static_cast<uint16_t>(hb);
    const auto vback = static_cast<uint16_t>(vb);
    // Indexed by Source. Compute the horizontal total before halving in 32 bits.
    const uint32_t values[]{
        h.active, h.front, h.sync, hback,
        v.active, v.front, v.sync, vback,
        request.hpositive, request.vpositive, raster_request::total(h) / 2u
    };
    uint32_t words[5]{};
    if (!detail::emit<Map>(values, words)) {
        return false;
    }

    output = {words[0], words[1], words[2], words[3], words[4],
              raster_counts::pack({{h.active, h.front, h.sync, hback},
                                   {v.active, v.front, v.sync, vback}})};
    return true;
}

} // namespace pectin::timing_program
