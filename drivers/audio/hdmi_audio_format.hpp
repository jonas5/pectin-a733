#pragma once

#include "audio_transport.hpp"
#include "iec_tags.hpp"
#include "bcm2712_resources.hpp"
#include "cta_rates.hpp"
#include "sample_clock.hpp"
#include "stereo_format.hpp"
#include "stereo_image.hpp"
#include "hdmi_packets.hpp"
#include "hdmi_sink.hpp"
#include "hdmi_clock_bcm2712.hpp"

#include <stddef.h>
#include <stdint.h>

namespace pectin::hdmi_audio {

inline constexpr uint32_t kChannels = 2;
inline constexpr uint32_t kBlockFrames = audio_transport::frames_per_block;
inline constexpr uint32_t kRingFrames = 64 * kBlockFrames;
inline constexpr uint32_t kDmaBytes = kRingFrames * kChannels * sizeof(uint32_t);

template<uint32_t Hz>
consteval uint32_t stereo_fields() noexcept {
    uint32_t word{};
    return stereo_format::encode(Hz, word) ? word : 0;
}

inline constexpr uint32_t kStereoChannels = stereo_fields<48000>() & 0x00ff0000u;
static_assert(kStereoChannels != 0);

struct PcmRate {
    uint32_t hz, mai_divider;
    uint8_t cta_bit, mai_code;
    uint8_t iec_code = status_rate(hz);

    constexpr uint32_t mai_format() const noexcept {
        return kStereoChannels | (uint32_t{mai_code} << 8);
    }

    static constexpr uint8_t status_rate(uint32_t hz) noexcept {
        audio_transport::FrequencyNibbles rate{};
        return audio_transport::frequency_nibbles(hz, rate) ? rate.actual : 0xff;
    }
    uint32_t n = hdmi_packets::base_n(hz);
};

template<uint32_t Hz>
consteval PcmRate pcm_rate() noexcept {
    constexpr uint32_t fields = stereo_fields<Hz>();
    static_assert(fields != 0, "Unsupported stereo rate");
    constexpr auto cta_bit = cta_rates::flag(Hz);
    static_assert(cta_bit != 0);
    // MAI encodes the reduced DVP/sample rate ratio as N : (M - 1).
    constexpr auto ratio = sample_clock::divide(bcm2712_resources::dvp_input_hz, Hz,
                                                UINT32_MAX >> 8, 256);
    static_assert(ratio.status == sample_clock::Status::exact);
    constexpr uint32_t divider = (ratio.numerator << 8) | (ratio.denominator - 1);
    constexpr PcmRate rate{Hz, divider,
                           cta_bit, static_cast<uint8_t>(fields >> 8)};
    static_assert(rate.mai_format() == fields);
    return rate;
}

// With no requested rate, the first supported entry wins.
inline constexpr PcmRate kPcmRates[] = {
    pcm_rate<48000>(),
    pcm_rate<44100>(),
    pcm_rate<32000>(),
    pcm_rate<96000>(),
    pcm_rate<88200>(),
    pcm_rate<192000>(),
    pcm_rate<176400>(),
};

static_assert([] {
    for (const auto &rate : kPcmRates)
        if (!rate.n || rate.iec_code > 15) return false;
    return true;
}());

constexpr const PcmRate *supported_rate(uint8_t mask, uint32_t hz) noexcept {
    for (const auto &rate : kPcmRates) {
        if ((mask & rate.cta_bit) && (hz == 0 || hz == rate.hz)) return &rate;
    }
    return nullptr;
}

constexpr uint32_t tmds_clock(uint32_t rm, uint32_t vco, uint32_t ref, uint32_t post) noexcept {
    constexpr auto p = hdmi_clock::policy;
    if ((ref & 0x23ffu) != hdmi_phy::reference ||
        (post & 31u) != hdmi_phy::post ||
        !(vco & p.divider_bias) || !(vco & hdmi_clock::divider_mask) || !(rm & p.count_tag)) return 0;
    return hdmi_clock::decode(rm & p.count_mask, vco & hdmi_clock::divider_mask);
}

inline uint8_t edid_lpcm_rates(const uint8_t *edid, size_t length) noexcept {
    return hdmi_packets::compatible_stereo_rates(edid, length);
}

// Store the software preamble tag in the low nibble of each MAI word.
constexpr uint32_t mai_tag(audio_transport::Preamble preamble) noexcept {
    using audio_transport::Preamble;
    using iec_tags::Role;
    constexpr auto w = iec_tags::tag(Role::W);
    constexpr auto b = iec_tags::tag(Role::B);
    constexpr auto m = iec_tags::tag(Role::M);
    return preamble == Preamble::W ? w : preamble == Preamble::B ? b : m;
}

constexpr uint32_t subframe(int16_t sample, uint32_t frame, unsigned channel, uint8_t iec_rate) noexcept {
    const audio_transport::ChannelStatus status{{0x04, 0, 0, iec_rate, 0x02}};
    using audio_transport::Channel;
    const auto part = audio_transport::encode_subframe(sample, status, frame,
                                                      channel ? Channel::right : Channel::left);
    return part.bits | mai_tag(part.preamble);
}

using AudioInfoFrame = stereo_image::Image;

consteval AudioInfoFrame stereo_info_frame() noexcept {
    struct Result { AudioInfoFrame image; bool valid; };
    constexpr auto encoded = [] {
        AudioInfoFrame words{};
        const bool ok = stereo_image::encode(hdmi_packets::stereo_frame().bytes, words);
        return Result{words, ok};
    }();
    static_assert(encoded.valid, "Unsupported stereo packet");
    return encoded.image;
}

using DmaControlBlock = audio_transport::Dma4Block;

constexpr bool dma_block(uint64_t samples, uint64_t block, uint64_t fifo, uint32_t dreq,
                         DmaControlBlock &out, bool int_enable = false) noexcept {
    // Pi 5 allocation and DMA cursor limits are narrower than the descriptor fields.
    constexpr uint64_t limit = 1ULL << 36;
    if (samples > limit - kDmaBytes || block > limit - sizeof(out) ||
        (samples >> 32) != ((samples + kDmaBytes) >> 32)) return false;
    return audio_transport::build_dma4_ring(samples, block, fifo, kDmaBytes, dreq, out, int_enable);
}

} // namespace pectin::hdmi_audio
