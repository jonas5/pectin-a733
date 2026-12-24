// SPDX-License-Identifier: MIT
#ifndef STEREO_READER_HPP
#define STEREO_READER_HPP

#include <stdint.h>

namespace stereo_reader {

struct Pair {
    int16_t left;
    int16_t right;
    bool left_status;
    bool right_status;
};

constexpr bool decode(uint32_t left_word, uint32_t right_word,
                      uint32_t index, Pair& out) noexcept {
    const auto valid = [](uint32_t word, uint32_t tag) noexcept {
        // Check the tag and require bits 4–11, V and U to be clear.
        if ((word & 0x30000FFFu) != tag) {
            return false;
        }

        // Fold bits 4–31, including status and parity, down to one bit.
        uint32_t bits = word >> 4;
        bits ^= bits >> 16;
        bits ^= bits >> 8;
        bits ^= bits >> 4;
        bits ^= bits >> 2;
        bits ^= bits >> 1;
        return (bits & 1u) == 0;
    };

    if (index >= 192 || !valid(left_word, index == 0 ? 8u : 2u) ||
        !valid(right_word, 4u)) {
        return false;
    }

    // C++20 conversion to int16_t preserves the low 16 bits, including the sign.
    const auto sample = [](uint32_t word) noexcept {
        return static_cast<int16_t>((word >> 12) & 0xFFFFu);
    };
    out = {sample(left_word), sample(right_word),
           (left_word & 0x40000000u) != 0, (right_word & 0x40000000u) != 0};
    return true;
}

} // namespace stereo_reader

#endif // STEREO_READER_HPP
