// SPDX-License-Identifier: MIT
#ifndef PECTIN_AVI_IMAGE_HPP
#define PECTIN_AVI_IMAGE_HPP

#include <stdint.h>

namespace pectin::avi_image {

// Little-endian words in packet RAM region A.
struct Image {
    uint32_t words[9];
};

// logical contains HB0..HB2, PB0 (checksum), then the 13 data bytes.
[[nodiscard]] constexpr bool encode(const uint8_t (&logical)[17], Image& out) noexcept {
    if (logical[0] != 0x82 || logical[1] != 0x02 || logical[2] != 0x0d) {
        return false;
    }

    // Only payload bytes 1–4 have a known mapping.
    for (unsigned i = 8; i < 17; ++i) {
        if (logical[i] != 0) {
            return false;
        }
    }

    unsigned sum = 0;
    for (uint8_t byte : logical) {
        sum += byte;
    }
    if (sum % 256 != 0) {
        return false;
    }

    out = Image{{
        0x000d0282u,
        uint32_t{logical[3]} | (uint32_t{logical[4]} << 8) |
            (uint32_t{logical[5]} << 16) | (uint32_t{logical[6]} << 24),
        logical[7],
    }};
    return true;
}

} // namespace pectin::avi_image

#endif
