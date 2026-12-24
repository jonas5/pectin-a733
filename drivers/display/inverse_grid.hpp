// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::inverse_grid {

namespace detail {
inline constexpr uint64_t ticks = uint64_t{1} << 16;
inline constexpr uint64_t unity = ticks * ticks;
} // namespace detail

// Both extents must be in [1, 4096].
constexpr uint32_t step(uint32_t source, uint32_t destination) noexcept {
    return static_cast<uint32_t>((uint64_t{source} * detail::ticks) / destination);
}

// Both inverse bounds take a quantized step in [16, 2^28].
constexpr uint32_t below(uint32_t step_ticks) noexcept {
    return static_cast<uint32_t>((detail::unity - 1) / step_ticks);
}

constexpr uint32_t at_most(uint32_t step_ticks) noexcept {
    return static_cast<uint32_t>(detail::unity / step_ticks);
}

} // namespace pectin::inverse_grid
