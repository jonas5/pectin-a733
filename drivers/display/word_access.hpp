// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace pectin::operations {

// Use one entry per distinct mapping. Borrow live, serialized regions throughout
// the operation. Ordering, numeric byte order and register semantics are external.
template<class Region>
struct Bank {
    const Region& region;
    uint64_t bytes;
};

struct Address {
    size_t bank;
    uint64_t offset;
};

struct Bits {
    uint32_t mask, value;
};

constexpr bool valid(Bits bits) noexcept {
    return bits.mask && !(bits.value & ~bits.mask);
}

// Start simultaneous assignments with Bits{}. No shifts by the word width.
[[nodiscard]] constexpr bool append(Bits& out, uint32_t low, uint32_t width,
                                    uint32_t value) noexcept {
    if (low >= 32 || !width || width > 32 - low || (out.value & ~out.mask))
        return false;
    const uint32_t limit = UINT32_MAX >> (32 - width);
    const uint32_t mask = limit << low;
    if (value > limit || (out.mask & mask)) return false;
    out = {out.mask | mask, out.value | (value << low)};
    return true;
}

constexpr bool fits(uint64_t bytes, uint64_t offset) noexcept {
    return offset <= UINT32_MAX && !(offset % 4) && offset <= bytes && bytes - offset >= 4;
}

template<class Region, size_t N>
constexpr bool valid(const Bank<Region> (&banks)[N], Address at) noexcept {
    return at.bank < N && fits(banks[at.bank].bytes, at.offset) && banks[at.bank].region.valid();
}

[[nodiscard]] constexpr bool read(const auto& banks, Address at, uint32_t& out) noexcept {
    if (!valid(banks, at)) return false;
    out = banks[at.bank].region.rd32(static_cast<uint32_t>(at.offset));
    return true;
}

// The *_word primitives borrow an already checked live bank and in-range
// word (fits). A masked replacement requires exclusive ordinary R/W semantics.
[[nodiscard]] constexpr bool replace_word(const auto& region, uint32_t offset,
                                          uint32_t mask, uint32_t bits) noexcept {
    if (offset % 4 || !valid({mask, bits})) return false;
    region.wr32(offset, (region.rd32(offset) & ~mask) | bits);
    return true;
}

template<uint64_t Bytes, uint64_t Offset, uint32_t Mask>
[[nodiscard]] constexpr bool replace(const auto& region, uint32_t bits) noexcept {
    static_assert(fits(Bytes, Offset) && Mask);
    return region.valid() && replace_word(region, Offset, Mask, bits);
}

struct Store { Address at; uint32_t value; };
struct Edit { Address at; Bits bits; };

constexpr bool valid(const auto& banks, Store op) noexcept { return valid(banks, op.at); }
constexpr bool valid(const auto& banks, Edit op) noexcept {
    return valid(op.bits) && valid(banks, op.at);
}

[[nodiscard]] constexpr bool write(const auto& banks, Store op) noexcept {
    if (!valid(banks, op)) return false;
    banks[op.at.bank].region.wr32(static_cast<uint32_t>(op.at.offset), op.value);
    return true;
}

[[nodiscard]] constexpr bool write(const auto& banks, Edit op) noexcept {
    return valid(banks, op.at) &&
           replace_word(banks[op.at.bank].region, static_cast<uint32_t>(op.at.offset),
                        op.bits.mask, op.bits.value);
}

} // namespace pectin::operations
