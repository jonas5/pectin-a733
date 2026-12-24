#pragma once
#include <stdint.h>

// Integer-only emulation. The exception handler has no live SIMD state.
// The SHA-3 operations work on each 64-bit lane alone, the SHA-512 ones on
// the whole register.
enum lane_op { Unsupported, XorThree, BitClearXor, RotateXor, XorRotate,
               HashFirst, HashSecond, ScheduleFirst, ScheduleSecond };

static inline enum lane_op vector_op(uint32_t word) {
    switch (word >> 21) {
    case 0xce000000u >> 21: return word & 0x8000 ? Unsupported : XorThree;
    case 0xce200000u >> 21: return word & 0x8000 ? Unsupported : BitClearXor;
    case 0xce600000u >> 21:
        switch (word & 0xfc00) {
        case 0x8000: return HashFirst;
        case 0x8400: return HashSecond;
        case 0x8800: return ScheduleSecond;
        case 0x8c00: return RotateXor;
        default: return Unsupported;
        }
    case 0xce800000u >> 21: return XorRotate;
    case 0xcec00000u >> 21: return (word & 0x1ffc00) == 0x8000 ? ScheduleFirst : Unsupported;
    default: return Unsupported;
    }
}

static inline int whole_register(enum lane_op op) {
    return op >= HashFirst;
}

static inline uint64_t rotate_right(uint64_t x, unsigned n) {
    return (x >> n) | (x << (64 - n));
}

// SHA512H, SHA512H2, SHA512SU0 and SHA512SU1 as the Arm architecture
// defines them. d is the destination's old value, [0] the low half.
static inline void sha512_result(enum lane_op op, const uint64_t d[2], const uint64_t n[2],
                                 const uint64_t m[2], uint64_t out[2]) {
    uint64_t high, low;
    switch (op) {
    case HashFirst:
        high = ((m[1] & n[0]) ^ (~m[1] & n[1])) +
               (rotate_right(m[1], 14) ^ rotate_right(m[1], 18) ^ rotate_right(m[1], 41)) + d[1];
        low = high + m[0];
        out[0] = ((low & m[1]) ^ (~low & n[0])) +
                 (rotate_right(low, 14) ^ rotate_right(low, 18) ^ rotate_right(low, 41)) + d[0];
        out[1] = high;
        return;
    case HashSecond:
        high = ((n[0] & m[1]) ^ (n[0] & m[0]) ^ (m[1] & m[0])) +
               (rotate_right(m[0], 28) ^ rotate_right(m[0], 34) ^ rotate_right(m[0], 39)) + d[1];
        out[0] = ((high & m[0]) ^ (high & m[1]) ^ (m[1] & m[0])) +
                 (rotate_right(high, 28) ^ rotate_right(high, 34) ^ rotate_right(high, 39)) + d[0];
        out[1] = high;
        return;
    case ScheduleFirst:
        out[0] = d[0] + (rotate_right(d[1], 1) ^ rotate_right(d[1], 8) ^ (d[1] >> 7));
        out[1] = d[1] + (rotate_right(n[0], 1) ^ rotate_right(n[0], 8) ^ (n[0] >> 7));
        return;
    case ScheduleSecond:
        out[1] = d[1] + (rotate_right(n[1], 19) ^ rotate_right(n[1], 61) ^ (n[1] >> 6)) + m[1];
        out[0] = d[0] + (rotate_right(n[0], 19) ^ rotate_right(n[0], 61) ^ (n[0] >> 6)) + m[0];
        return;
    default: __builtin_unreachable();
    }
}

static inline uint64_t lane_result(enum lane_op op, uint64_t n, uint64_t m,
                                   uint64_t a, unsigned rotate) {
    switch (op) {
    case XorThree: return n ^ a ^ m;
    case BitClearXor: return (m & ~a) ^ n;
    case RotateXor: return ((m >> 63) | (m << 1)) ^ n;
    case XorRotate: {
        const uint64_t pair = n ^ m;
        return (pair >> rotate) | (pair << ((0u - rotate) & 63));
    }
    default: __builtin_unreachable();
    }
}
