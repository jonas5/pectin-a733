// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace pectin::audio_wire {

inline constexpr uint32_t max_parameter = 0xfffffu;
enum class Rounding { exact, nearest_cts };

// link_hz is the TMDS clock in Hz.
// nearest_cts rounds link_hz * N / (128 * nominal_hz) with ties upward.
[[nodiscard]] constexpr bool valid_recovery(uint32_t link_hz, uint32_t nominal_hz,
                                             uint32_t n, uint32_t cts,
                                             Rounding rounding) noexcept {
    if (!link_hz || !nominal_hz || !n || n > max_parameter || !cts || cts > max_parameter)
        return false;

    // Both products, even with half a CTS step added, fit in 59 bits.
    const uint64_t clock = uint64_t{link_hz} * n;
    const uint64_t step = uint64_t{128} * nominal_hz;
    const uint64_t target = step * cts;
    if (rounding == Rounding::exact)
        return clock == target;
    return rounding == Rounding::nearest_cts &&
           target - step / 2 <= clock && clock < target + step / 2;
}

// Logical header and payload bytes in wire order, excluding error correction.
struct AcrPacket {
    uint8_t header[3];
    uint8_t subpackets[4][7];
};

enum class AcrStatus { invalid, no_update, valid };

[[nodiscard]] constexpr AcrStatus verify_acr(const AcrPacket& packet, uint32_t link_hz,
                                              uint32_t nominal_hz, Rounding rounding) noexcept {
    const auto& h = packet.header;
    const auto& p = packet.subpackets[0];
    if (h[0] != 1 || h[1] || h[2] || p[0] || p[1] > 0xf || p[4] > 0xf)
        return AcrStatus::invalid;
    for (size_t i = 1; i < 4; ++i)
        for (size_t j = 0; j < 7; ++j)
            if (packet.subpackets[i][j] != p[j])
                return AcrStatus::invalid;

    const uint32_t cts = (uint32_t{p[1]} << 16) | (uint32_t{p[2]} << 8) | p[3];
    const uint32_t n = (uint32_t{p[4]} << 16) | (uint32_t{p[5]} << 8) | p[6];
    if (!cts)
        return AcrStatus::no_update;
    return valid_recovery(link_hz, nominal_hz, n, cts, rounding)
        ? AcrStatus::valid : AcrStatus::invalid;
}

struct StereoPair {
    int32_t channel1;
    int32_t channel2;
    bool flat;
};

// Caller identifies Layout 0 and decodes each channel and flat flag.
// Compare present pairs in time order. Absent slots carry no expectations.
[[nodiscard]] constexpr bool verify_layout0(uint8_t header0, uint8_t header1,
                                             const StereoPair (&slots)[4],
                                             const StereoPair* expected, size_t count) noexcept {
    if (header0 != 2 || count > 4 || (count && !expected))
        return false;
    if ((header1 & 0xfu) != (1u << count) - 1u)
        return false;
    for (size_t i = 0; i < count; ++i) {
        if (slots[i].flat != expected[i].flat ||
            slots[i].channel1 != expected[i].channel1 ||
            slots[i].channel2 != expected[i].channel2)
            return false;
    }
    return true;
}

} // namespace pectin::audio_wire
