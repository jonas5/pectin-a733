// SPDX-License-Identifier: MIT
#pragma once

namespace pectin::plane_geometry {

using Word = unsigned;
using Wide = unsigned long long;
static_assert(~Word{0} == 0xffff'ffffULL);

struct Dimensions {
    Wide width;
    Wide height;
    constexpr bool operator==(const Dimensions&) const = default;
};

struct Plane {
    Dimensions size;
    Wide pitch_bytes;
    constexpr bool operator==(const Plane&) const = default;
};

// Plane word indices start immediately after channel control.
struct PlaneWords {
    Word w3;
    Word w7;
    constexpr bool operator==(const PlaneWords&) const = default;
};

constexpr Plane decode_plane(PlaneWords words) {
    return {{(words.w3 & 0xffffu) + 1u, (words.w3 >> 16) + 1u}, words.w7};
}

[[nodiscard]] constexpr bool encode_plane(Plane plane, PlaneWords& out) {
    const auto [width, height] = plane.size;
    if (width == 0 || width > 65536 || height == 0 || height > 65536 ||
        plane.pitch_bytes > 0xffff'ffffULL)
        return false;

    out = {static_cast<Word>(((height - 1) << 16) | (width - 1)),
           static_cast<Word>(plane.pitch_bytes)};
    return true;
}

// Mask bit 31 before decoding the channel width. Its hardware function is unknown.
inline constexpr Word observed_control_bit = 0x8000'0000u;

constexpr Dimensions decode_channel(Word control) {
    return {((control & ~observed_control_bit) >> 16) + 1u, (control & 0xffffu) + 1u};
}

// Only the dimension bits are returned. The caller owns bit 31.
[[nodiscard]] constexpr bool encode_channel(Dimensions size, Word& out) {
    if (size.width == 0 || size.width > 32768 || size.height == 0 || size.height > 65536)
        return false;

    out = static_cast<Word>(((size.width - 1) << 16) | (size.height - 1));
    return true;
}

constexpr bool matches(PlaneWords words, Word control, Plane reference) {
    return decode_plane(words) == reference && decode_channel(control) == reference.size;
}

} // namespace pectin::plane_geometry
