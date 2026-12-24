// SPDX-License-Identifier: MIT
#ifndef EDID_DETAILED_TIMING_HPP
#define EDID_DETAILED_TIMING_HPP

#include <stddef.h>
#include <stdint.h>

namespace edid {

inline constexpr size_t detailed_timing_size = 18;

enum class Polarity : uint8_t { unavailable, negative, positive };

// Horizontal counts are in pixels, vertical counts in encoded lines.
struct AxisTiming {
    uint16_t active;
    uint16_t blanking;
    uint16_t front_porch;
    uint16_t sync_width;
    uint8_t border;  // Per side, outside the blanking count.

    // Negative results expose inconsistent counts without unsigned wraparound.
    [[nodiscard]] constexpr int32_t back_porch() const noexcept {
        return static_cast<int32_t>(blanking) - front_porch - sync_width;
    }

    constexpr bool operator==(const AxisTiming&) const noexcept = default;
};

struct DetailedTiming {
    uint16_t clock_10khz;
    AxisTiming horizontal;
    AxisTiming vertical;
    // Uninterpreted. The pair may describe millimetres, a ratio or undefined size.
    uint16_t image_width;
    uint16_t image_height;
    uint8_t flags;

    [[nodiscard]] constexpr uint32_t clock_hz() const noexcept {
        return static_cast<uint32_t>(clock_10khz) * 10000u;
    }

    [[nodiscard]] constexpr bool interlaced() const noexcept {
        return (flags & 0x80u) != 0;
    }

    [[nodiscard]] constexpr bool separate_digital_sync() const noexcept {
        return (flags & 0x18u) == 0x18u;
    }

    [[nodiscard]] constexpr Polarity horizontal_polarity() const noexcept {
        if (!separate_digital_sync()) return Polarity::unavailable;
        return (flags & 0x02u) ? Polarity::positive : Polarity::negative;
    }

    [[nodiscard]] constexpr Polarity vertical_polarity() const noexcept {
        if (!separate_digital_sync()) return Polarity::unavailable;
        return (flags & 0x04u) ? Polarity::positive : Polarity::negative;
    }

    constexpr bool operator==(const DetailedTiming&) const noexcept = default;
};

// Decode just the first descriptor. On false, leave out unchanged.
[[nodiscard]] constexpr bool decode_detailed_timing(
    const uint8_t* bytes, size_t length, DetailedTiming& out) noexcept {
    if (bytes == nullptr || length < detailed_timing_size) return false;

    const auto join = [](unsigned high, unsigned low) constexpr noexcept {
        return static_cast<uint16_t>((high << 8) | low);
    };
    const uint16_t clock = join(bytes[1], bytes[0]);
    if (clock == 0) return false;

    const unsigned sync = bytes[11];
    out = DetailedTiming{
        .clock_10khz = clock,
        .horizontal = {
            .active = join(bytes[4] >> 4, bytes[2]),
            .blanking = join(bytes[4] & 0x0fu, bytes[3]),
            .front_porch = join(sync >> 6, bytes[8]),
            .sync_width = join((sync >> 4) & 3u, bytes[9]),
            .border = bytes[15],
        },
        .vertical = {
            .active = join(bytes[7] >> 4, bytes[5]),
            .blanking = join(bytes[7] & 0x0fu, bytes[6]),
            .front_porch = static_cast<uint16_t>(((sync & 0x0cu) << 2) | (bytes[10] >> 4)),
            .sync_width = static_cast<uint16_t>(((sync & 3u) << 4) | (bytes[10] & 0x0fu)),
            .border = bytes[16],
        },
        .image_width = join(bytes[14] >> 4, bytes[12]),
        .image_height = join(bytes[14] & 0x0fu, bytes[13]),
        .flags = bytes[17],
    };
    return true;
}

}  // namespace edid

#endif
