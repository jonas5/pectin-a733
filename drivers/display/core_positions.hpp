// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>

// BCM2708 field positions. Access rules and sync polarity depend on the controller.
namespace pectin {
namespace video {
inline constexpr uint32_t enable = uint32_t{1} << 31;
inline constexpr uint32_t ufen = uint32_t{1} << 30;
inline constexpr uint32_t frame_counter_reset = uint32_t{1} << 29;
inline constexpr uint32_t v_polarity = uint32_t{1} << 28;
inline constexpr uint32_t h_polarity = uint32_t{1} << 27;
inline constexpr uint32_t clear_rgb = uint32_t{1} << 23;
inline constexpr uint32_t blank_pixels = uint32_t{1} << 18;
} // namespace video

namespace fifo {
inline constexpr uint32_t master_slave_n = uint32_t{1} << 0;
inline constexpr uint32_t recenter = uint32_t{1} << 6;
inline constexpr uint32_t recenter_done = uint32_t{1} << 14;
inline constexpr uint32_t aggregate_mask = 0x0000efffu;
} // namespace fifo

namespace scheduler {
inline constexpr uint32_t mode_request = uint32_t{1} << 0;
inline constexpr uint32_t mode_active = uint32_t{1} << 1;
inline constexpr uint32_t ignore_vsync_predictions = uint32_t{1} << 5;
inline constexpr uint32_t manual_format = uint32_t{1} << 15;
} // namespace scheduler

namespace packet {
static_assert(sizeof(uint32_t) == 4);
inline constexpr size_t group_count = 14;
inline constexpr size_t words_per_group = 9;
inline constexpr size_t group_bytes = words_per_group * sizeof(uint32_t);
inline constexpr size_t storage_bytes = group_count * group_bytes;

inline constexpr uint32_t configuration_mask = 0x00013fffu;
inline constexpr uint32_t status_mask = 0x00003fffu;
inline constexpr uint32_t configuration_only_bit = configuration_mask & ~status_mask;

// Packet RAM group and enable bit are independent. Offsets are relative to packet RAM.
template <size_t Group, size_t Bit>
    requires (Group < group_count && Bit < 14)
struct Slot {
    static constexpr size_t group = Group;
    static constexpr size_t bit = Bit;
    static constexpr uint32_t mask = uint32_t{1} << Bit;
    static constexpr size_t byte_offset = Group * group_bytes;

    template <size_t Word>
        requires (Word < words_per_group)
    [[nodiscard]] static constexpr size_t word_offset() {
        return byte_offset + Word * sizeof(uint32_t);
    }

    [[nodiscard]] static constexpr uint32_t enable(uint32_t value) {
        return value | mask;
    }

    [[nodiscard]] static constexpr uint32_t disable(uint32_t value) {
        return value & ~mask;
    }
};
} // namespace packet
} // namespace pectin
