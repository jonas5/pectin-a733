// SPDX-License-Identifier: MIT
#ifndef IEC_TAGS_HPP
#define IEC_TAGS_HPP

#include <stdint.h>

namespace iec_tags {

enum class Role { B, M, W };

constexpr uint32_t tag(Role role) noexcept {
    switch (role) {
        case Role::B: return 8;
        case Role::M: return 2;
        case Role::W: return 4;
    }
    return 0;
}

constexpr bool insert(uint32_t payload, Role role, uint32_t& result) noexcept {
    const uint32_t value = tag(role);
    if (value == 0 || (payload & 0xFu) != 0) {
        return false;
    }
    result = payload | value;
    return true;
}

} // namespace iec_tags

#endif
