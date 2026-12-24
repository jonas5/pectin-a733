// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace pectin::hdmi_packets {

struct EdidAudio {
    uint8_t rates;  // Bits 0..6 in CTA order, 32 through 192 kHz.
    bool complete; // All blocks declared by a trusted base are present.
    bool malformed; // Detected error within the fields examined.
};

namespace detail {

enum class Profile { inspection, compatibility };

constexpr bool block_checksum(const uint8_t* block) noexcept {
    uint32_t sum = 0;
    for (size_t i = 0; i < 128; ++i) sum += block[i];
    return (sum & 255) == 0;
}

template<Profile profile>
constexpr void audio_collection(const uint8_t* block, EdidAudio& result) noexcept {
    const size_t end = block[2];
    for (size_t pos = 4; pos < end;) {
        const auto header = block[pos++];
        const size_t length = header & 31;
        if (length > end - pos) {
            if constexpr (profile == Profile::inspection) result.malformed = true;
            return;
        }
        const auto* payload = block + pos;
        pos += length;
        if (header >> 5 != 1) continue;
        if (!length || length % 3) {
            if constexpr (profile == Profile::inspection) result.malformed = true;
            continue;
        }
        for (size_t i = 0; i < length; i += 3) {
            const auto* sad = payload + i;
            if (((sad[0] >> 3) & 15) != 1) continue;
            if constexpr (profile == Profile::compatibility) {
                if (sad[0] & 0x80) continue;
            } else if ((sad[0] & 0x80) || (sad[1] & 0x80) || (sad[2] & 0xf8)) {
                result.malformed = true;
            }
            if ((sad[0] & 7) && (sad[2] & 1)) result.rates |= sad[1] & 0x7f;
        }
    }
}

template<Profile profile>
constexpr EdidAudio parse_edid(const uint8_t* bytes, size_t size) noexcept {
    if (!bytes || size < 128) return {};
    constexpr uint8_t header[] = {0, 255, 255, 255, 255, 255, 255, 0};
    for (size_t i = 0; i < sizeof(header); ++i)
        if (bytes[i] != header[i]) return {0, false, true};
    if (!block_checksum(bytes)) return {0, false, true};

    const size_t declared = 1u + bytes[126];
    const size_t available = size / 128;
    EdidAudio result{};
    if constexpr (profile == Profile::inspection) result.complete = available >= declared;
    int flags = -1;
    for (size_t i = 1; i < declared && i < available; ++i) {
        const auto* block = bytes + 128 * i;
        if (!block_checksum(block)) {
            if constexpr (profile == Profile::inspection) result.malformed = true;
            continue;
        }
        if (block[0] != 2) continue;
        const auto end = block[2];
        const bool invalid_end = end != 0 && (end < 4 || end > 127);
        if constexpr (profile == Profile::inspection) {
            if (block[1] != 2 && block[1] != 3) continue;
            if (flags != -1 && flags != block[3]) result.malformed = true;
            flags = block[3];
        } else if (invalid_end) {
            continue; // Reject even the flag in compatibility mode.
        }
        if (block[3] & 0x40) result.rates |= 7;
        if constexpr (profile == Profile::inspection) {
            if (block[1] == 2) continue; // No collection in revision 2.
            if (invalid_end) {
                result.malformed = true;
                continue;
            }
        }
        audio_collection<profile>(block, result);
    }
    return result;
}

} // namespace detail

// Keep valid rates from complete blocks even if later extensions are missing.
constexpr EdidAudio inspect_edid(const uint8_t* bytes, size_t size) noexcept {
    return detail::parse_edid<detail::Profile::inspection>(bytes, size);
}

constexpr uint8_t stereo_rates(const uint8_t* bytes, size_t size) noexcept {
    return inspect_edid(bytes, size).rates;
}

// Ignore extensions with invalid offsets and audio descriptors with bit 7 set in byte 1.
constexpr uint8_t compatible_stereo_rates(const uint8_t* bytes, size_t size) noexcept {
    return detail::parse_edid<detail::Profile::compatibility>(bytes, size).rates;
}

// Host-order binary32 word scaled by 2^15, truncated toward zero and clipped.
constexpr int16_t to_pcm16(uint32_t word) noexcept {
    const auto exponent = (word >> 23) & 255;
    const auto fraction = word & 0x7fffff;
    const bool negative = word >> 31;
    if (exponent == 255 && fraction) return 0;
    if (exponent >= 127) return negative ? -32768 : 32767;
    if (exponent < 112) return 0;
    // 24-bit significand times 2^(E - 127 - 23 + 15).
    const int32_t magnitude = (0x800000u | fraction) >> (135 - exponent);
    return static_cast<int16_t>(negative ? -magnitude : magnitude);
}

} // namespace pectin::hdmi_packets
