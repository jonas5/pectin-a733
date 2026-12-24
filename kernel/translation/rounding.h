#pragma once
#include <stdint.h>

// FEAT_JSCVT and FEAT_FRINTTS, which JavaScript engines and Rosetta 2 use and the Cortex-A76 does not
// have. Integer arithmetic only, because the shim must not touch EL0's FP registers. FRINT from Project
// Malum (Cam396).
//
//   FJCVTZS Wd, Dn                 0x1e7e0000
//   FRINT32/64 Z/X, scalar         0x1e284000   bit 15 X, bit 16 64-bit range, bit 22 double
//   FRINT32/64 Z/X, vector         0x0e21e800   bit 29 X, bit 12 64-bit range, bit 22 double, bit 30 Q

#define FPSR_IOC 0x01u
#define FPSR_IXC 0x10u
#define FPSR_IDC 0x80u
#define FPCR_FZ  (1u << 24)
#define TOWARD_ZERO 3u

struct float_format { unsigned fraction, exponent; };
static const struct float_format kSingle = {23, 8}, kDouble = {52, 11};

// value rounded to an integer in [-2^limit, 2^limit). NaN, infinity and results out of range give -2^limit.
// mode is FPCR.RMode: 0 nearest even, 1 up, 2 down, 3 toward zero.
static inline uint64_t round_float(uint64_t value, struct float_format format, unsigned limit, unsigned mode,
                                   int flush, uint32_t *flags) {
    const unsigned fb = format.fraction, sign_bit = fb + format.exponent;
    const int bias = (1 << (format.exponent - 1)) - 1;
    const uint64_t top = (1ULL << format.exponent) - 1ULL, fraction = value & ((1ULL << fb) - 1ULL);
    const uint64_t biased = (value >> fb) & top;
    const uint64_t sign = value & (1ULL << sign_bit), negative = sign != 0ULL;
    const uint64_t least = 1ULL << sign_bit | (uint64_t)(bias + (int)limit) << fb;
    const int e = (int)biased - bias;

    if (biased == 0ULL && fraction == 0ULL) return value;
    if (biased == 0ULL && flush) { *flags |= FPSR_IDC; return sign; }
    if (biased == top || e > (int)limit) { *flags |= FPSR_IOC; return least; }
    if (e >= (int)fb) {
        if (e == (int)limit && value != least) { *flags |= FPSR_IOC; return least; }
        return value;
    }

    // Integer part, and the rest compared with one half: 0 zero, 1 below, 2 equal, 3 above.
    const uint64_t mantissa = (biased ? 1ULL << fb : 0ULL) | fraction;
    uint64_t integer = 0;
    unsigned rest = 1;
    if (e >= -1) {
        const unsigned shift = fb - (unsigned)e;
        const uint64_t half = 1ULL << (shift - 1), low = mantissa & (2ULL * half - 1ULL);
        integer = mantissa >> shift;
        rest = low == 0ULL ? 0 : low < half ? 1 : low == half ? 2 : 3;
    }
    if (rest) {
        const int up = mode == 0u ? rest == 3 || (rest == 2 && (integer & 1ULL))
                     : mode == 1u ? !negative : mode == 2u ? (int)negative : 0;
        integer += (uint64_t)up;
    }
    if (integer > (1ULL << limit) - !negative) { *flags |= FPSR_IOC; return least; }
    if (rest) *flags |= FPSR_IXC;
    if (integer == 0ULL) return sign;
    const unsigned p = 63u - (unsigned)__builtin_clzll(integer);
    return sign | (uint64_t)(bias + (int)p) << fb | ((integer << (fb - p)) & ((1ULL << fb) - 1ULL));
}

// The low 32 bits of the value truncated toward zero, 0 for NaN, infinity and |x| >= 2^84. exact is set
// when nothing was lost: no fraction, in the range of int32_t and not -0.0.
static inline uint32_t to_javascript_int(uint64_t bits, int flush, uint32_t *exact, uint32_t *flags) {
    const uint32_t sign = (uint32_t)(bits >> 63);
    const int e = (int)((bits >> 52) & 0x7ffu) - 1023;
    const uint64_t fraction = bits & 0x000fffffffffffffULL;
    *exact = 0u;
    if (e >= 84) { *flags |= FPSR_IOC; return 0u; }
    if (e < 0) {
        if ((bits << 1) == 0ULL) *exact = !sign;
        else *flags |= (e == -1023 && flush) ? FPSR_IDC : FPSR_IXC;
        return 0u;
    }
    const uint64_t mantissa = 1ULL << 52 | fraction;
    const uint64_t magnitude = e >= 52 ? mantissa << (e - 52) : mantissa >> (52 - e);
    const int inexact = e < 52 && (mantissa & ((1ULL << (52 - e)) - 1ULL)) != 0ULL;
    const int in_range = e < 31 || (e == 31 && sign && (fraction >> 21) == 0ULL);
    if (!in_range) *flags |= FPSR_IOC;
    else if (inexact) *flags |= FPSR_IXC;
    *exact = in_range && !inexact;
    return sign ? 0u - (uint32_t)magnitude : (uint32_t)magnitude;
}

// Results of round_registers. Bits 15:8 are the FPSR flags to add, bit 16 is the new Z flag for ROUNDED_TO_WREG.
#define ROUNDED_NONE    0u  // another instruction, v unchanged
#define ROUNDED_TO_VREG 1u  // v is the new Vd
#define ROUNDED_TO_WREG 2u  // v[0] is the new Xd, NZCV becomes 0Z00

static inline int is_rounding(uint32_t w) {
    return (w & 0xfffffc00u) == 0x1e7e0000u || (w & 0xffbe7c00u) == 0x1e284000u || (w & 0x9fbfec00u) == 0x0e21e800u;
}

// v holds Vn.
static inline uint32_t round_registers(uint32_t w, uint64_t v[2], uint32_t fpcr) {
    const int flush = (fpcr & FPCR_FZ) != 0u;
    uint32_t flags = 0u;
    if ((w & 0xfffffc00u) == 0x1e7e0000u) {
        uint32_t exact;
        v[0] = to_javascript_int(v[0], flush, &exact, &flags);
        return ROUNDED_TO_WREG | flags << 8 | exact << 16;
    }
    const int scalar = (w & 0xffbe7c00u) == 0x1e284000u;
    if (!scalar && (w & 0x9fbfec00u) != 0x0e21e800u) return ROUNDED_NONE;
    const int wide = (w >> 22) & 1u, q = (w >> 30) & 1u;
    if (!scalar && wide && !q) return ROUNDED_NONE;  // reserved
    const int current_mode = (w >> (scalar ? 15 : 29)) & 1u;
    const unsigned limit = (w >> (scalar ? 16 : 12)) & 1u ? 63 : 31;
    const unsigned mode = current_mode ? (fpcr >> 22) & 3u : TOWARD_ZERO;
    const unsigned halves = scalar || !q ? 1 : 2;
    for (unsigned i = 0; i < 2; ++i) {
        const uint64_t in = v[i];
        if (i >= halves) v[i] = 0ULL;
        else if (wide) v[i] = round_float(in, kDouble, limit, mode, flush, &flags);
        else {
            v[i] = round_float(in & 0xffffffffULL, kSingle, limit, mode, flush, &flags);
            if (!scalar) v[i] |= round_float(in >> 32, kSingle, limit, mode, flush, &flags) << 32;
        }
    }
    return ROUNDED_TO_VREG | flags << 8;
}
