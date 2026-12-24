// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::raster_counts {

template<class T>
struct Axis {
    T active;
    T front_porch;
    T sync_width;
    T back_porch;

    constexpr bool operator==(const Axis&) const = default;
};

struct Geometry {
    Axis<uint32_t> horizontal; // pixels
    Axis<uint32_t> vertical;   // lines

    constexpr bool operator==(const Geometry&) const = default;
};

struct Counts {
    Axis<uint16_t> horizontal;
    Axis<uint16_t> vertical;

    constexpr bool operator==(const Counts&) const = default;
};

struct Words {
    uint32_t first;
    uint32_t second;
    uint32_t third;
    uint32_t fourth;

    constexpr bool operator==(const Words&) const = default;
};

namespace detail {

constexpr uint32_t pair(uint16_t high, uint16_t low) {
    return (uint32_t{high} << 16) | low;
}

constexpr Axis<uint16_t> split(uint32_t first, uint32_t second) {
    return {static_cast<uint16_t>(second & 0xffffu), static_cast<uint16_t>(second >> 16),
            static_cast<uint16_t>(first & 0xffffu), static_cast<uint16_t>(first >> 16)};
}

} // namespace detail

// Unchecked by design. Each input count already fits one unsigned half.
[[nodiscard]] constexpr Words pack(Counts counts) {
    const auto h = counts.horizontal;
    const auto v = counts.vertical;
    return {detail::pair(h.back_porch, h.sync_width), detail::pair(h.front_porch, h.active),
            detail::pair(v.back_porch, v.sync_width), detail::pair(v.front_porch, v.active)};
}

[[nodiscard]] constexpr Counts unpack(Words words) {
    return {detail::split(words.first, words.second), detail::split(words.third, words.fourth)};
}

template<class T>
struct Result {
    bool ok;
    T value; // Only meaningful when ok is true.
};

// These checks concern integer representation only. Zero counts are representable.
[[nodiscard]] constexpr Result<Words> encode(Geometry geometry, uint32_t pixels_per_count) {
    if (pixels_per_count == 0) {
        return {};
    }
    const auto exact = [pixels_per_count](uint32_t pixels) {
        return pixels % pixels_per_count == 0 && pixels / pixels_per_count <= UINT16_MAX;
    };
    const auto h = geometry.horizontal;
    const auto v = geometry.vertical;
    if (!exact(h.active) || !exact(h.front_porch) || !exact(h.sync_width) || !exact(h.back_porch) ||
        v.active > UINT16_MAX || v.front_porch > UINT16_MAX ||
        v.sync_width > UINT16_MAX || v.back_porch > UINT16_MAX) {
        return {};
    }
    const auto count = [pixels_per_count](uint32_t pixels) {
        return static_cast<uint16_t>(pixels / pixels_per_count);
    };
    const Counts counts{
        {count(h.active), count(h.front_porch), count(h.sync_width), count(h.back_porch)},
        {static_cast<uint16_t>(v.active), static_cast<uint16_t>(v.front_porch),
         static_cast<uint16_t>(v.sync_width), static_cast<uint16_t>(v.back_porch)}};
    return {true, pack(counts)};
}

[[nodiscard]] constexpr Result<Geometry> decode(Words words, uint32_t pixels_per_count) {
    if (pixels_per_count == 0) {
        return {};
    }
    const Counts counts = unpack(words);
    const auto h = counts.horizontal;
    const auto v = counts.vertical;
    const uint32_t limit = UINT32_MAX / pixels_per_count;
    if (h.active > limit || h.front_porch > limit || h.sync_width > limit || h.back_porch > limit) {
        return {};
    }
    return {true, {{h.active * pixels_per_count, h.front_porch * pixels_per_count,
                    h.sync_width * pixels_per_count, h.back_porch * pixels_per_count},
                   {v.active, v.front_porch, v.sync_width, v.back_porch}}};
}

} // namespace pectin::raster_counts
