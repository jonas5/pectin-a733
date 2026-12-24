// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace pectin::hdmi_packets {

template <size_t Size>
struct Frame {
    uint8_t bytes[Size];
};

using AudioFrame = Frame<14>;
using AviFrame = Frame<17>;

struct Ratio {
    uint64_t numerator;
    uint64_t denominator;
};

struct Cts {
    Ratio exact;
    uint32_t nearest;
    bool integral;
};

namespace detail {

template <size_t Size>
constexpr void checksum(Frame<Size>& frame) noexcept {
    uint32_t sum = 0;
    for (auto byte : frame.bytes) sum += byte;
    frame.bytes[3] = static_cast<uint8_t>(0u - sum);
}

struct NValues {
    uint32_t hz32;
    uint32_t hz44;
    uint32_t hz48;
};

constexpr uint32_t select_n(NValues values, uint32_t sample_hz) noexcept {
    switch (sample_hz) {
        case 32000: return values.hz32;
        case 44100: return values.hz44;
        case 48000: return values.hz48;
        case 88200: return values.hz44 * 2;
        case 96000: return values.hz48 * 2;
        case 176400: return values.hz44 * 4;
        case 192000: return values.hz48 * 4;
        default: return 0;
    }
}

constexpr uint64_t gcd(uint64_t a, uint64_t b) noexcept {
    while (b) {
        const auto remainder = a % b;
        a = b;
        b = remainder;
    }
    return a;
}

constexpr void cancel(uint64_t& a, uint64_t& b) noexcept {
    const auto divisor = gcd(a, b);
    a /= divisor;
    b /= divisor;
}

constexpr bool valid_clock(Ratio hz) noexcept {
    if (!hz.denominator) return false;
    const auto whole = hz.numerator / hz.denominator;
    return whole >= 25000000 &&
           (whole < 600000000 || (whole == 600000000 && hz.numerator % hz.denominator == 0));
}

constexpr uint32_t max_field = (1u << 20) - 1;

} // namespace detail

// Zero denotes an unsupported sample rate or, for recommended_n, an unknown clock.
constexpr uint32_t base_n(uint32_t sample_hz) noexcept {
    return detail::select_n({4096, 6272, 6144}, sample_hz);
}

constexpr bool supported_rate(uint32_t sample_hz) noexcept {
    return base_n(sample_hz) != 0;
}

constexpr uint32_t recommended_n(Ratio tmds_hz, uint32_t sample_hz) noexcept {
    if (!tmds_hz.denominator) return 0;
    detail::cancel(tmds_hz.numerator, tmds_hz.denominator);
    const auto matches = [tmds_hz](uint64_t hz, uint64_t divisor) {
        const auto common = detail::gcd(hz, divisor);
        return tmds_hz.numerator == hz / common && tmds_hz.denominator == divisor / common;
    };
    if (matches(74250000, 1) || matches(148500000, 1)) return base_n(sample_hz);
    if (matches(25200000000, 1001)) return detail::select_n({4576, 7007, 6864}, sample_hz);
    if (matches(74250000000, 1001)) return detail::select_n({11648, 17836, 11648}, sample_hz);
    if (matches(148500000000, 1001)) return detail::select_n({11648, 8918, 5824}, sample_hz);
    return 0;
}

// The stream supplies the LPCM format, sample rate and sample width.
constexpr AudioFrame stereo_frame() noexcept {
    AudioFrame frame{{0x84, 1, 10, 0, 1}};
    detail::checksum(frame);
    return frame;
}

// All bool-returning builders leave out unchanged on failure.
constexpr bool audio_frame(uint32_t sample_hz, AudioFrame& out) noexcept {
    if (!supported_rate(sample_hz)) return false;
    out = stereo_frame();
    return true;
}

constexpr bool avi_frame(bool a0, uint32_t aspect, uint32_t r, uint32_t vic, AviFrame& out) noexcept {
    if (aspect > 2 || (r != 0 && r != 8) || vic > 127) return false;
    AviFrame frame{{0x82, 2, 13, 0, static_cast<uint8_t>(a0 ? 0x10 : 0),
                    static_cast<uint8_t>((aspect << 4) | r), 8, static_cast<uint8_t>(vic)}};
    detail::checksum(frame);
    out = frame;
    return true;
}

namespace detail {

constexpr bool valid_n(uint32_t sample_hz, uint32_t n) noexcept {
    return supported_rate(sample_hz) && n <= max_field &&
           300 * n <= 128 * sample_hz && 128 * sample_hz <= 1500 * n;
}

} // namespace detail

// Fast whole-Hz path. The validated operands bound both products to 64 bits.
constexpr bool nearest_cts(uint32_t tmds_hz, uint32_t sample_hz, uint32_t n,
                           uint32_t& out) noexcept {
    if (tmds_hz < 25000000 || tmds_hz > 600000000 || !detail::valid_n(sample_hz, n))
        return false;
    const uint64_t numerator = uint64_t{tmds_hz} * n;
    const uint64_t denominator = 128 * sample_hz;
    if (numerator > detail::max_field * denominator) return false;
    out = static_cast<uint32_t>((numerator + denominator / 2) / denominator);
    return true;
}

// Cancel every numerator/denominator pair before multiplying. A nonintegral
// result needs varying transmitted CTS values to attain the exact average.
constexpr bool calculate_cts(Ratio tmds_hz, uint32_t sample_hz, uint32_t n, Cts& out) noexcept {
    if (!detail::valid_clock(tmds_hz) || !detail::valid_n(sample_hz, n)) return false;
    auto a = tmds_hz.numerator;
    auto b = tmds_hz.denominator;
    uint64_t c = n;
    uint64_t d = 128 * sample_hz;
    detail::cancel(a, b);
    detail::cancel(c, d);
    detail::cancel(a, d);
    detail::cancel(c, b);
    if (a > UINT64_MAX / c || b > UINT64_MAX / d) return false;
    const auto numerator = a * c;
    const auto denominator = b * d;
    const auto whole = numerator / denominator;
    const auto remainder = numerator % denominator;
    if (whole > detail::max_field || (whole == detail::max_field && remainder)) return false;
    const auto nearest = whole + (remainder >= denominator - remainder);
    out = {{numerator, denominator}, static_cast<uint32_t>(nearest), remainder == 0};
    return true;
}

} // namespace pectin::hdmi_packets
