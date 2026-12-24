// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::display_guard {

// count is the actual number of accessible words. The tag and capacity
// describe the request independently of any fields in the reply.
constexpr bool frame(const uint32_t* words, uint32_t count, uint32_t tag,
                     uint32_t capacity_bytes, uint32_t required_bytes) noexcept {
    // Dividing first leaves room for both rounding and six framing words.
    const uint32_t value_words = capacity_bytes / 4u + (capacity_bytes % 4u != 0u);
    if (!words || !tag || count != 6u + value_words || count > UINT32_MAX / 4u ||
        required_bytes > capacity_bytes) {
        return false;
    }

    // The reported length may exceed storage. It never locates the terminator.
    constexpr uint32_t response = 0x80000000u;
    return words[0] == count * 4u && words[1] == response &&
           words[2] == tag && words[3] == capacity_bytes &&
           (words[4] & response) != 0u &&
           (words[4] & 0x7fffffffu) >= required_bytes &&
           words[count - 1u] == 0u;
}

} // namespace pectin::display_guard
