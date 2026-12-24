#pragma once
#include "flagm.h"
#include "rounding.h"

// Scalar SSE instructions of x86_64 programs (Rosetta 2).
//
// Rosetta translates ADDSD, MINSS, CMPLTSD and similar into one scalar Arm instruction each and relies on
// a mode of Apple cores in which these keep the upper part of the register and treat NaN and zero as x86
// does. The Cortex-A76 has no such mode. tools/rosetta/hook.c replaces them with ordinary instructions.
// NaN results, and code that leaves no register free, use undefined instructions with the same registers,
// which end up here. From Project Malum (Cam396).
//
//   Arm                                             changed
//   FMUL FDIV FADD FSUB FMAX FMIN                   bit 31 set
//   FSQRT FCVT FRINTN/P/M/Z/A/X/I, Rd == Rn         bit 31 set
//   FCMEQ, scalar, Rd == Rm                         bit 23 set
//   FCMGE FCMGT, scalar, Rd == Rm                   bit 29 clear, bit 11 set

enum x86_operation {  // positions in the table of x86_float.S
    X86Mul, X86Div, X86Add, X86Sub, X86Max, X86Min,
    X86Unary = 8,         // plus the instruction's opcode field, 3 to 15
    X86Equal = 24, X86GreaterEqual, X86Greater, X86None
};

static inline enum x86_operation x86_operation(uint32_t w) {
    const uint32_t wide = (w >> 22) & 1u;
    if ((w & 0xffa00c00u) == 0x9e200800u) {
        const uint32_t opcode = (w >> 12) & 15u;
        return opcode <= 5u ? (enum x86_operation)opcode : X86None;
    }
    if ((w & 0xffa07c00u) == 0x9e204000u) {
        const uint32_t opcode = (w >> 15) & 63u;
        if (opcode > 15u || !((0xdf38u >> opcode) & 1u) || opcode == 4u + wide) return X86None;
        return (enum x86_operation)(X86Unary + opcode);
    }
    switch (w & 0xffa0fc00u) {
    case 0x5ea0e400u: return X86Equal;
    case 0x5e20ec00u: return X86GreaterEqual;
    case 0x5ea0ec00u: return X86Greater;
    default: return X86None;
    }
}

// Runs an operation with the FPU and returns the FPSR flags it raised. wide selects double precision.
// The result replaces v[0]. Live FP registers, FPSR and FPCR come back unchanged.
uint32_t x86_run(enum x86_operation operation, uint32_t wide, uint64_t v[2], uint32_t fpcr);

// Vd, Vn and Vm of the instruction. The result replaces vd.
struct float_operands { uint64_t vd[2], vn[2], vm[2]; };

static inline uint32_t x86_float(uint32_t w, struct float_operands *operands, uint32_t fpcr) {
    const enum x86_operation operation = x86_operation(w);
    if (operation == X86None) return ROUNDED_NONE;
    const uint32_t wide = (w >> 22) & 1u;
    const uint64_t mask = wide ? ~0ULL : 0xffffffffULL;
    const uint64_t infinity = wide ? 0x7ff0000000000000ULL : 0x7f800000ULL;
    const uint64_t quiet = wide ? 1ULL << 51 : 1ULL << 22, sign = wide ? 1ULL << 63 : 1ULL << 31;
    uint64_t v[2] = {operands->vn[0] & mask, operands->vm[0] & mask};
    const int nan_n = (v[0] & ~sign) > infinity, nan_m = (v[1] & ~sign) > infinity;
    uint32_t flags = 0u;

    if (operation <= X86Sub && (nan_n || nan_m)) {
        // The first NaN, made quiet. Arm prefers a signaling one.
        if ((nan_n && !(v[0] & quiet)) || (nan_m && !(v[1] & quiet))) flags = FPSR_IOC;
        v[0] = (nan_n ? v[0] : v[1]) | quiet;
    } else {
        flags = x86_run(operation, wide, v, fpcr & (3u << 22));
        // An invalid operation gives a negative NaN on x86, and a positive one on Arm.
        const int makes_nan = operation <= X86Sub || operation == X86Unary + 3;
        if (makes_nan && !nan_n && (v[0] & ~sign) > infinity) v[0] |= sign;
    }

    // Operations with two inputs and a separate result keep the upper part of the first one.
    if (operation <= X86Min) {
        operands->vd[0] = operands->vn[0];
        operands->vd[1] = operands->vn[1];
    }
    const int wide_result = operation == X86Unary + 4 ? 0 : operation == X86Unary + 5 ? 1 : (int)wide;
    operands->vd[0] = wide_result ? v[0] : (operands->vd[0] & ~0xffffffffULL) | (v[0] & 0xffffffffULL);
    return ROUNDED_TO_VREG | flags << 8;
}

// Everything the shim does with FP registers. The result is one of rounding.h.
static inline uint32_t float_registers(uint32_t w, struct float_operands *operands, uint32_t fpcr, int translated) {
    if (is_rounding(w)) {
        operands->vd[0] = operands->vn[0];
        operands->vd[1] = operands->vn[1];
        return round_registers(w, operands->vd, fpcr);
    }
    return translated ? x86_float(w, operands, fpcr) : ROUNDED_NONE;
}

// UCOMISD reports a NaN in the parity flag, which Rosetta keeps in an NZCV bit that only Apple cores have.
// tools/rosetta makes it read V instead, so AXFLAG, which follows each FCMP, must not clear V.
static inline uint32_t translated_flagm_result(uint32_t w, uint32_t nzcv, uint64_t x, int translated) {
    const uint32_t result = flagm_result(w, nzcv, x);
    return w == 0xd500405fu && translated ? result | (nzcv & FLAG_V) : result;
}
