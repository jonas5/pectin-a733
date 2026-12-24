// SPDX-License-Identifier: MIT
#ifndef STEREO_FORMAT_HPP
#define STEREO_FORMAT_HPP

#include <stdint.h>

namespace stereo_format {

[[nodiscard]] constexpr bool encode(uint32_t hz, uint32_t& out) noexcept {
    uint32_t code;
    switch (hz) {
    case  32000: code =  7; break;
    case  44100: code =  8; break;
    case  48000: code =  9; break;
    case  88200: code = 11; break;
    case  96000: code = 12; break;
    case 176400: code = 14; break;
    case 192000: code = 15; break;
    default: return false;
    }

    constexpr uint32_t channels = 2;
    out = (channels << 16) | (code << 8);
    return true;
}

} // namespace stereo_format

#endif
