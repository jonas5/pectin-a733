#pragma once
#include <stdint.h>

// FEAT_FlagM (Armv8.4) and FEAT_FlagM2 (Armv8.5), which the Cortex-A76 does not have. Rosetta 2 uses
// them to turn Arm flags into x86 flags. Only NZCV changes. From Project Malum (Cam396).
//
//   CFINV                   0xd500401f
//   XAFLAG                  0xd500403f
//   AXFLAG                  0xd500405f
//   SETF8 Wn, SETF16 Wn     0x3a00080d, 0x3a00480d
//   RMIF Xn, #shift, #mask  0xba000400

#define FLAG_N 8u
#define FLAG_Z 4u
#define FLAG_C 2u
#define FLAG_V 1u
#define FLAGM_NONE 0xffffffffu

// The new NZCV as a 4-bit value, or FLAGM_NONE for any other instruction. x is Xn, with 31 as zero.
static inline uint32_t flagm_result(uint32_t w, uint32_t nzcv, uint64_t x) {
    const int z = (nzcv & FLAG_Z) != 0, c = (nzcv & FLAG_C) != 0, v = (nzcv & FLAG_V) != 0;

    if (w == 0xd500401fu) return nzcv ^ FLAG_C;
    if (w == 0xd500403fu)
        return (!c && !z ? FLAG_N : 0u) | (z && c ? FLAG_Z : 0u) | (c || z ? FLAG_C : 0u) | (!c && z ? FLAG_V : 0u);
    if (w == 0xd500405fu) return (z || v ? FLAG_Z : 0u) | (c && !v ? FLAG_C : 0u);

    if ((w & 0xffffbc1fu) == 0x3a00080du) {
        const unsigned top = (w & 0x4000u) ? 15 : 7;
        const uint32_t sign = (uint32_t)(x >> top) & 1u, next = (uint32_t)(x >> (top + 1)) & 1u;
        const int zero = (x & ((2ULL << top) - 1ULL)) == 0ULL;
        return (sign ? FLAG_N : 0u) | (zero ? FLAG_Z : 0u) | (nzcv & FLAG_C) | (sign ^ next);
    }
    if ((w & 0xffe07c10u) == 0xba000400u) {
        const unsigned shift = (w >> 15) & 63u;
        const uint32_t mask = w & 15u;
        const uint32_t rotated = (uint32_t)(shift ? x >> shift | x << (64u - shift) : x);
        return (nzcv & ~mask) | (rotated & mask);
    }
    return FLAGM_NONE;
}
