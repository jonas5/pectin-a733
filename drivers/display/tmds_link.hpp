// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::tmds_link {

// Progressive RGB, 8 bits per component, no pixel repetition. The input is
// the full pixel clock in Hz, including blanking, in characters/s per lane.
inline constexpr uint64_t ordinary_max_rate = 340'000'000;
inline constexpr uint64_t high_max_rate = 600'000'000;

inline constexpr uint8_t scdc_address = 0x54; // Seven-bit DDC address.

inline constexpr uint8_t config_offset = 0x20;
inline constexpr uint8_t scrambling_mask = 0x01;
inline constexpr uint8_t ratio_1_40_mask = 0x02;
inline constexpr uint8_t config_mask = scrambling_mask | ratio_1_40_mask;

// Use a 1:10 ratio without scrambling and 1:40 when scrambling is required.
inline constexpr uint8_t ordinary_config = 0;
inline constexpr uint8_t high_config = config_mask;

inline constexpr uint8_t detection_offset = 0x21;
inline constexpr uint8_t detection_mask = 0x01;

inline constexpr uint8_t lock_offset = 0x40;
inline constexpr uint8_t clock_mask = 0x01;
inline constexpr uint8_t channel_0_mask = 0x02;
inline constexpr uint8_t channel_1_mask = 0x04;
inline constexpr uint8_t channel_2_mask = 0x08;
inline constexpr uint8_t channel_lock_mask = channel_0_mask | channel_1_mask | channel_2_mask;
inline constexpr uint8_t clock_and_lock_mask = clock_mask | channel_lock_mask;

enum class Rate { invalid, ordinary, high };

// Classification does not check the sink's advertised rates, formats or
// SCDC support. Ordinary unscrambled operation need not use SCDC.
[[nodiscard]] constexpr Rate classify(uint64_t characters_per_second) noexcept {
    if (characters_per_second == 0 || characters_per_second > high_max_rate)
        return Rate::invalid;
    return characters_per_second <= ordinary_max_rate ? Rate::ordinary : Rate::high;
}

struct Link {
    Rate rate;
    // The following fields are meaningful only for a valid rate.
    uint64_t bits_per_second_per_lane;
    uint64_t cable_clock_quarter_hz; // Four units per Hz, including fractional clocks.
    uint8_t config_bits;
};

[[nodiscard]] constexpr Link requirements(uint64_t characters_per_second) noexcept {
    const Rate rate = classify(characters_per_second);
    if (rate == Rate::invalid)
        return {Rate::invalid, 0, 0, 0};

    const bool high = rate == Rate::high;
    return {rate,
            characters_per_second * 10,
            high ? characters_per_second : characters_per_second * 4,
            high ? high_config : ordinary_config};
}

struct Read {
    bool available;
    uint8_t value; // Ignored when unavailable.
};

enum class State { unknown, clear, set };

struct Observations {
    State scrambling_configured;
    State ratio_1_40_configured;
    State scrambling_detected;
    State clock_detected;
    State channel_0_locked;
    State channel_1_locked;
    State channel_2_locked;
};

[[nodiscard]] constexpr Observations observe(Read config, Read detection, Read lock) noexcept {
    const auto flag = [](Read byte, uint8_t mask) {
        if (!byte.available)
            return State::unknown;
        return (byte.value & mask) ? State::set : State::clear;
    };
    return {flag(config, scrambling_mask),
            flag(config, ratio_1_40_mask),
            flag(detection, detection_mask),
            flag(lock, clock_mask),
            flag(lock, channel_0_mask),
            flag(lock, channel_1_mask),
            flag(lock, channel_2_mask)};
}

} // namespace pectin::tmds_link
