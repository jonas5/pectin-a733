// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace pectin::audio_transport {

// After resampling, encode the new rate in byte 3 and the original rate in the high nibble of byte 4.
struct FrequencyNibbles {
    uint8_t actual;
    uint8_t original;
};

constexpr bool frequency_nibbles(uint32_t hz, FrequencyNibbles& out) noexcept {
    switch (hz) {
        case  32000: out = {0x3, 0xc}; break;
        case  44100: out = {0x0, 0xf}; break;
        case  48000: out = {0x2, 0xd}; break;
        case  88200: out = {0x8, 0x7}; break;
        case  96000: out = {0xa, 0x5}; break;
        case 176400: out = {0xc, 0x3}; break;
        case 192000: out = {0xe, 0x1}; break;
        default: return false;
    }
    return true;
}

// The caller supplies complete status, including copy and category signalling.
struct ChannelStatus {
    uint8_t bytes[24];
};

enum class Preamble { B, M, W };

struct Subframe {
    uint32_t bits; // Slots 4 through 31. The low nibble stays clear.
    Preamble preamble;
};

struct StereoFrame {
    Subframe left;
    Subframe right;
};

inline constexpr size_t frames_per_block = 192;

enum class Channel { left, right };

constexpr Subframe encode_subframe(int16_t sample, const ChannelStatus& status,
                                   size_t frame_index, Channel channel) noexcept {
    const size_t index = frame_index % frames_per_block;
    const Preamble preamble = channel == Channel::right ? Preamble::W
                            : index == 0 ? Preamble::B : Preamble::M;
    const uint32_t c = (status.bytes[index / 8] >> (index % 8)) & 1u;
    const uint32_t pcm = static_cast<uint16_t>(sample);
    const uint32_t bits = (pcm << 12) | (c << 30);

    // Fold slots 4 through 30 into one parity bit.
    uint32_t parity = bits ^ (bits >> 16);
    parity ^= parity >> 8;
    parity ^= parity >> 4;
    parity ^= parity >> 2;
    parity ^= parity >> 1;
    return {bits | ((parity & 1u) << 31), preamble};
}

// Keep a shared stereo frame index across buffer boundaries.
constexpr StereoFrame encode_frame(int16_t left, int16_t right,
                                   const ChannelStatus& left_status,
                                   const ChannelStatus& right_status,
                                   size_t frame_index) noexcept {
    return {encode_subframe(left, left_status, frame_index, Channel::left),
            encode_subframe(right, right_status, frame_index, Channel::right)};
}

struct alignas(32) Dma4Block {
    uint32_t words[8];
};

static_assert(sizeof(Dma4Block) == 32);

// BCM2711 DMA4 field limits only. The caller must supply reachable bus
// addresses, the address of this block on that bus and the correct request.
constexpr bool build_dma4_ring(uint64_t samples, uint64_t block, uint64_t fifo,
                               uint64_t bytes, uint32_t request, Dma4Block& out,
                               bool int_enable = false) noexcept {
    constexpr uint64_t payload_limit = uint64_t{1} << 40;
    constexpr uint64_t block_limit = uint64_t{1} << 37;
    constexpr uint64_t read_size = 16;
    constexpr uint64_t write_size = 4;
    if (!request || request > 31 || !bytes || bytes > 0x3fffffff || bytes % read_size)
        return false;
    if (!samples || samples % read_size || samples > payload_limit - bytes)
        return false;
    if (!block || block % sizeof(Dma4Block) || block > block_limit - sizeof(Dma4Block))
        return false;
    if (!fifo || fifo % write_size || fifo > payload_limit - write_size)
        return false;

    const uint64_t samples_end = samples + bytes;
    const uint64_t block_end = block + sizeof(Dma4Block);
    const uint64_t fifo_end = fifo + write_size;
    if ((samples < block_end && block < samples_end) ||
        (samples < fifo_end && fifo < samples_end) ||
        (block < fifo_end && fifo < block_end))
        return false;

    constexpr uint32_t ti_inten = 1u << 0;
    constexpr uint32_t paced_write = 1u << 15;
    constexpr uint32_t single_write = 1u << 2;
    constexpr uint32_t increment = 1u << 12;
    constexpr uint32_t read_128 = 2u << 13;
    out = {{
        paced_write | (request << 9) | single_write | (int_enable ? ti_inten : 0u),
        static_cast<uint32_t>(samples),
        static_cast<uint32_t>(samples >> 32) | increment | read_128,
        static_cast<uint32_t>(fifo),
        static_cast<uint32_t>(fifo >> 32),
        static_cast<uint32_t>(bytes),
        static_cast<uint32_t>(block >> 5),
        0
    }};
    return true;
}

} // namespace pectin::audio_transport
