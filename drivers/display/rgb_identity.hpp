// SPDX-License-Identifier: MIT
#ifndef PECTIN_RGB_IDENTITY_HPP
#define PECTIN_RGB_IDENTITY_HPP

#include <stdint.h>

namespace pectin::rgb_identity {

inline constexpr uint32_t unity = uint32_t{1} << 13;

// Row-major [R, G, B, 1] coefficients, first cell in the low half.
inline constexpr uint32_t words[6] = {
    unity,       0,  // R
    unity << 16, 0,  // G
    0,       unity,  // B
};

}  // namespace pectin::rgb_identity

#endif
