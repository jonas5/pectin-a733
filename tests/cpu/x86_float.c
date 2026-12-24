// Compares x86_float.h with this Mac's cores in the mode that Rosetta 2 uses: FPCR.NEP keeps the upper part
// of the register, and FPCR.AH follows the x86 rules for NaN, minimum, maximum and underflow.
#include "x86_float.h"
#include <stdio.h>
#include <sys/sysctl.h>

struct state { uint64_t v[2][2], fpsr, fpcr; };
#define FPCR_AH  (1u << 1)
#define FPCR_NEP (1u << 2)

// Each entry is one instruction and a return. Two inputs: v0 = v1 op v0, one input: v0 = op v0.
extern const uint32_t entries[], entries_end[];
void execute(const uint32_t *entry, struct state *state);
__asm__(".text\n.balign 4\n"
    "_entries:\n"
    ".irp op, fmul, fdiv, fadd, fsub, fmax, fmin, fcmeq, fcmge, fcmgt\n"
    "\\op s0, s1, s0\nret\n\\op d0, d1, d0\nret\n.endr\n"
    ".irp op, fsqrt, frintn, frintp, frintm, frintz, frinta, frintx, frinti\n"
    "\\op s0, s0\nret\n\\op d0, d0\nret\n.endr\n"
    "fcvt s0, d0\nret\nfcvt d0, s0\nret\n"
    "_entries_end:\n"
    "_execute:\n"
    "stp x29, x30, [sp, #-16]!\nmov x9, x0\nmov x10, x1\nmrs x11, fpcr\n"
    "ldp q0, q1, [x10]\nldp x13, x14, [x10, #32]\nmsr fpcr, x14\nmsr fpsr, x13\n"
    "blr x9\n"
    "mrs x13, fpsr\nmsr fpcr, x11\nstp q0, q1, [x10]\nstr x13, [x10, #32]\n"
    "ldp x29, x30, [sp], #16\nret\n");

// The change tools/rosetta makes.
static uint32_t changed(uint32_t w) {
    if (w >> 24 == 0x1e) return w | 1u << 31;
    return w & (1u << 29) ? (w & ~(1u << 29)) | 1u << 11 : w | 1u << 23;
}

static uint64_t next(void) {
    static uint64_t state = 0x2545f4914f6cdd1dULL;
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

static uint64_t number(struct float_format format) {
    const uint64_t bias = (1ULL << (format.exponent - 1)) - 1, fraction = next() & ((1ULL << format.fraction) - 1);
    const uint64_t sign = (next() & 1) << (format.fraction + format.exponent);
    const uint64_t some = next() & 1 ? fraction : next() & 1 ? 0 : fraction & ~0ULL << (next() % format.fraction);
    const uint64_t ones = ((1ULL << format.fraction) - 1) ^ (next() & 3);
    switch (next() % 11) {
    case 0: return sign | some;                                                 // zero and subnormal
    case 1: return sign | (2 * bias + 1) << format.fraction | some;             // infinity and NaN
    case 2: return sign | (1 + next() % 4) << format.fraction | some;           // about to underflow
    case 3: return sign | (2 * bias - next() % 4) << format.fraction | some;    // about to overflow
    case 4: return sign | (next() % (2 * bias + 1)) << format.fraction | some;
    case 5: return sign | (bias / 2 + next() % 60) << format.fraction | some;   // products near the limits
    case 6: return sign | bias << format.fraction;                              // one
    case 7: return sign | (next() % 3) << format.fraction | ones;               // rounds to the smallest normal
    case 8: return sign | (bias - 127 + next() % 3) << format.fraction | ones;  // the same as a single
    default: return sign | (bias - 3 + next() % 60) << format.fraction | some;
    }
}

int main(void) {
    int supported = 0;
    size_t size = sizeof supported;
    if (sysctlbyname("hw.optional.arm.FEAT_AFP", &supported, &size, NULL, 0) || !supported) {
        puts("SKIP x86 floating point: this Mac has no FEAT_AFP");
        return 0;
    }
    unsigned long checked = 0, underflows = 0;
    for (const uint32_t *entry = entries; entry != entries_end; entry += 2) {
        const uint32_t w = *entry;
        const int wide = (w >> 22) & 1u;
        for (unsigned i = 0; i < 400000; ++i) {
            struct state in = {.fpcr = (next() & 3) << 22};
            for (unsigned half = 0; half < 4; ++half)
                in.v[half >> 1][half & 1] = wide ? number(kDouble) : number(kSingle) | number(kSingle) << 32;
            struct state got = in;
            got.fpcr |= FPCR_AH | FPCR_NEP;
            execute(entry, &got);

            const uint32_t word = changed(w);
            const uint64_t *n = in.v[(w >> 5) & 31], *m = in.v[0];
            struct float_operands operands = {{in.v[0][0], in.v[0][1]}, {n[0], n[1]}, {m[0], m[1]}};
            uint32_t result = float_registers(word, &operands, (uint32_t)in.fpcr, 1);
            uint32_t flags = result >> 8;
            // The one difference, see x86_float.S.
            const int narrow = !wide || w >> 10 == 0x1e624000u >> 10;
            const uint64_t tiny = narrow ? operands.vd[0] & 0x7fffffffu : operands.vd[0] & ~(1ULL << 63);
            if ((flags ^ got.fpsr) == 8 && tiny == (narrow ? 0x00800000ULL : 0x0010000000000000ULL)) {
                flags ^= 8;
                ++underflows;
            }
            if ((result & 0xffu) != ROUNDED_TO_VREG || operands.vd[0] != got.v[0][0] || operands.vd[1] != got.v[0][1] ||
                flags != (got.fpsr & 0x1f)) {
                printf("%08x -> %08x (%016llx %016llx, %016llx %016llx, fpcr %llx): %016llx %016llx %llx, "
                       "emulated %016llx %016llx %x\n", w, word, in.v[0][1], in.v[0][0], in.v[1][1], in.v[1][0], in.fpcr,
                       got.v[0][1], got.v[0][0], got.fpsr, operands.vd[1], operands.vd[0], flags);
                return 1;
            }
            ++checked;
        }
    }
    printf("PASS %lu x86 floating point results match this Mac, %lu with another underflow flag\n", checked, underflows);
}
