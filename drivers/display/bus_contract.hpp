// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::bus_contract {

struct Resource {
    uint64_t base;
    uint32_t size;
    uint32_t frequency_hz;
};

// Disabled device-tree nodes describe the address ranges but do not guarantee clock availability.
[[nodiscard]] constexpr bool lookup(uint32_t port, Resource& out) {
    if (port > 1)
        return false;
    out = {port == 0 ? 0x107d508200ULL : 0x107d508280ULL, 0x58, 97500};
    return true;
}

constexpr bool single_bit(uint32_t mask) {
    return mask != 0 && (mask & (mask - 1)) == 0;
}

constexpr bool valid_policy(uint32_t qualifier, uint32_t selector_mask,
                            uint32_t ready, uint32_t error) {
    return single_bit(qualifier) && selector_mask != 0 &&
           (qualifier & selector_mask) == 0 &&
           single_bit(ready) && single_bit(error) && ready != error;
}

template <uint32_t Qualifier, uint32_t SelectorMask, uint32_t Ready, uint32_t Error>
struct Policy {
    static_assert(valid_policy(Qualifier, SelectorMask, Ready, Error),
                  "Clock and status masks must be valid and disjoint within each register");

    static constexpr uint32_t transfer_clock(uint32_t original) {
        return Qualifier | ((original & Qualifier) ? original & SelectorMask : 0);
    }

    static constexpr bool complete(uint32_t status) {
        return (status & (Ready | Error)) == Ready;
    }
};

} // namespace pectin::bus_contract
