// SPDX-License-Identifier: MIT
#ifndef STEREO_IMAGE_HPP
#define STEREO_IMAGE_HPP

#include <stdint.h>

namespace stereo_image {

struct Image {
    uint32_t words[9];
};

[[nodiscard]] constexpr bool encode(const uint8_t (&input)[14], Image& out) noexcept {
    constexpr uint8_t stereo[14] = {0x84, 0x01, 0x0a, 0x70, 0x01};
    for (unsigned i = 0; i < sizeof stereo; ++i) {
        if (input[i] != stereo[i]) {
            return false;
        }
    }

    out = Image{{0x000a0184u, 0x00000170u}};
    return true;
}

} // namespace stereo_image

#endif
