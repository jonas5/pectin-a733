// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "plane_geometry.hpp"

namespace pectin::plane_program {

template <size_t N>
struct Layout {
    uint32_t words[N];
    uint32_t channel_tag;
    size_t geometry_index, context_index, high_index, low_index, pitch_index;
    uint32_t high_mask, pitch_mask;
};

template <size_t N>
struct Image {
    uint32_t words[N];
    uint32_t control;
    constexpr bool operator==(const Image&) const = default;
};

constexpr bool low_mask(uint32_t mask) {
    return mask != 0 && (mask & (mask + 1u)) == 0;
}

// Every inserted field must have exclusive use of its bits.
template <size_t N>
consteval bool valid_layout(const Layout<N>& layout) {
    const size_t indices[] = {layout.geometry_index, layout.context_index, layout.high_index,
                              layout.low_index, layout.pitch_index};
    for (size_t i = 0; i < 5; ++i) {
        if (indices[i] >= N)
            return false;
        for (size_t j = 0; j < i; ++j)
            if (indices[j] == indices[i])
                return false;
    }
    return low_mask(layout.high_mask) && low_mask(layout.pitch_mask) &&
           (layout.channel_tag & ~plane_geometry::observed_control_bit) == 0 &&
           layout.words[layout.geometry_index] == 0 &&
           layout.words[layout.context_index] == 0 &&
           layout.words[layout.low_index] == 0 &&
           (layout.words[layout.high_index] & layout.high_mask) == 0 &&
           (layout.words[layout.pitch_index] & layout.pitch_mask) == 0;
}

namespace detail {

template <auto L, size_t I = 0, size_t N>
constexpr void fixed_words(Image<N>& out) {
    if constexpr (I != L.geometry_index && I != L.context_index && I != L.high_index &&
                  I != L.low_index && I != L.pitch_index)
        out.words[I] = L.words[I];
    if constexpr (I + 1 < N)
        fixed_words<L, I + 1>(out);
}

} // namespace detail

// Projection keeps the selected low bits of the upper address word and pitch.
// Neither mode truncates dimensions. Failure leaves the image untouched.
template <auto L, size_t N>
[[nodiscard]] constexpr bool project(plane_geometry::Plane plane, uint32_t context,
                                     uint64_t address, Image<N>& out) {
    static_assert(valid_layout<N>(L), "Invalid positions, masks or fixed bits");
    const auto high = static_cast<uint32_t>(address >> 32);
    plane.pitch_bytes &= L.pitch_mask;
    plane_geometry::PlaneWords encoded{};
    plane_geometry::Word dimensions{};
    if (!plane_geometry::encode_channel(plane.size, dimensions) ||
        !plane_geometry::encode_plane(plane, encoded))
        return false;

    detail::fixed_words<L>(out);
    out.words[L.geometry_index] = encoded.w3;
    out.words[L.context_index] = context;
    out.words[L.high_index] = L.words[L.high_index] | (high & L.high_mask);
    out.words[L.low_index] = static_cast<uint32_t>(address);
    out.words[L.pitch_index] = L.words[L.pitch_index] | encoded.w7;
    out.control = L.channel_tag | dimensions;
    return true;
}

template <auto L, size_t N>
[[nodiscard]] constexpr bool checked(plane_geometry::Plane plane, uint32_t context,
                                     uint64_t address, Image<N>& out) {
    if ((address >> 32) > L.high_mask || plane.pitch_bytes > L.pitch_mask)
        return false;
    return project<L>(plane, context, address, out);
}

// Byte addresses of aligned 32-bit words. Relative offsets select a register
// group and spacing selects consecutive channels in that group.
[[nodiscard]] constexpr bool channel_address(uint64_t base_bytes, uint64_t spacing_bytes,
                                             uint64_t relative_bytes, uint32_t count,
                                             uint32_t channel, uint64_t& out) {
    if (channel >= count || spacing_bytes == 0 ||
        ((base_bytes | spacing_bytes | relative_bytes) & 3u) ||
        relative_bytes > UINT64_MAX - base_bytes)
        return false;
    const auto first = base_bytes + relative_bytes;
    if (channel > (UINT64_MAX - first) / spacing_bytes)
        return false;
    out = first + channel * spacing_bytes;
    return true;
}

// Only the start wraps. The complete image must fit linearly in the word bank.
template <size_t N>
[[nodiscard]] constexpr bool list_address(uint64_t base_bytes, uint32_t slots,
                                          uint64_t logical_word_index, uint64_t& out) {
    static_assert(N > 0);
    if ((base_bytes & 3u) || slots < N)
        return false;
    const auto start = logical_word_index % slots;
    if (start > slots - N || start + N - 1 > (UINT64_MAX - base_bytes) / 4u)
        return false;
    out = base_bytes + start * 4u;
    return true;
}

} // namespace pectin::plane_program
