// Runs the instructions that the Cortex-A76 lacks on this Mac and compares them with their emulation.
#include "flagm.h"
#include "rounding.h"
#include <assert.h>
#include <stdio.h>

struct state { uint64_t v[2], x, nzcv, fpsr, fpcr; };

// Each entry is one instruction on register 0 and a return.
extern const uint32_t entries[], entries_end[];
void execute(const uint32_t *entry, struct state *state);
__asm__(".arch armv8.5-a\n.text\n.balign 4\n"
    "_entries:\n"
    ".irp word, 0xd500401f, 0xd500403f, 0xd500405f, 0x3a00080d, 0x3a00480d, 0x1e7e0000\n.inst \\word\nret\n.endr\n"
    ".irp form, 0, 1, 2, 3\n"
    ".irp size, 0, 1\n.inst 0x1e284000 | \\form << 15 | \\size << 22\nret\n.endr\n"
    ".irp size, 0, 0x40000000, 0x40400000\n.inst 0x0e21e800 | (\\form & 1) << 29 | (\\form >> 1) << 12 | \\size\nret\n.endr\n"
    ".endr\n"
    ".set field, 0\n.rept 1024\n.inst 0xba000400 | (field >> 4) << 15 | (field & 15)\nret\n.set field, field + 1\n.endr\n"
    "_entries_end:\n"
    "_execute:\n"
    "stp x29, x30, [sp, #-16]!\nmov x9, x0\nmov x10, x1\nmrs x11, fpcr\n"
    "ldr q0, [x10]\nldp x0, x12, [x10, #16]\nldp x13, x14, [x10, #32]\n"
    "msr fpcr, x14\nmsr fpsr, x13\nmsr nzcv, x12\n"
    "blr x9\n"
    "mrs x12, nzcv\nmrs x13, fpsr\nmsr fpcr, x11\n"
    "str q0, [x10]\nstp x0, x12, [x10, #16]\nstr x13, [x10, #32]\n"
    "ldp x29, x30, [sp], #16\nret\n");

static uint64_t next(void) {
    static uint64_t state = 0x2545f4914f6cdd1dULL;
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

// Near the limits of the integer types, whole and half numbers, zero, subnormal, infinite or NaN.
static uint64_t number(struct float_format format) {
    const uint64_t bias = (1ULL << (format.exponent - 1)) - 1, fraction = next() & ((1ULL << format.fraction) - 1);
    const uint64_t sign = (next() & 1) << (format.fraction + format.exponent);
    const uint64_t round = next() % 3 ? ~0ULL << (next() % format.fraction) : ~0ULL;
    const uint64_t few = next() & 1 ? 0 : 1ULL << (next() % format.fraction);
    switch (next() % 6) {
    case 0: return sign | (next() & 1 ? 0 : fraction);
    case 1: return sign | (2 * bias + 1) << format.fraction | (next() & 1 ? 0 : fraction);
    case 2: return sign | (bias + 29 + next() % 4) << format.fraction | (fraction & round);
    case 3: return sign | (bias + 61 + next() % 4) << format.fraction | few;
    case 4: return sign | (bias - 3 + next() % 6) << format.fraction | few;
    default: return sign | (bias - 4 + next() % 92) << format.fraction | (fraction & round);
    }
}

int main(void) {
    unsigned long checked = 0;
    for (const uint32_t *entry = entries; entry != entries_end; entry += 2) {
        const uint32_t w = *entry;
        const int floating = is_rounding(w), wide = (w >> 22) & 1u;
        for (unsigned i = 0; i < (floating ? 200000 : 2000); ++i) {
            struct state in = {.x = next() & 3 ? next() : next() & 0x1ffff, .nzcv = next() & 0xf0000000u,
                               .fpcr = (next() & 7) << 22};
            for (unsigned half = 0; half < 2; ++half)
                in.v[half] = wide ? number(kDouble) : number(kSingle) | number(kSingle) << 32;
            struct state want = in, got = in;
            if (floating) {
                const uint32_t result = round_registers(w, want.v, (uint32_t)in.fpcr);
                want.fpsr = result >> 8 & 0xffu;
                if ((result & 0xffu) == ROUNDED_TO_WREG) {
                    want.x = want.v[0];
                    want.v[0] = in.v[0];
                    want.nzcv = (uint64_t)(result >> 16) << 30;
                }
            } else {
                const uint32_t nzcv = flagm_result(w, (uint32_t)in.nzcv >> 28, w >> 29 == 6u ? 0 : in.x);
                assert(nzcv != FLAGM_NONE);
                want.nzcv = (uint64_t)nzcv << 28;
            }
            execute(entry, &got);
            if (got.v[0] != want.v[0] || got.v[1] != want.v[1] || got.x != want.x || got.nzcv != want.nzcv ||
                got.fpsr != want.fpsr) {
                printf("%08x(%016llx %016llx, x %llx, nzcv %llx, fpcr %llx): %016llx %016llx %llx %llx %llx, "
                       "emulated %016llx %016llx %llx %llx %llx\n", w, in.v[0], in.v[1], in.x, in.nzcv, in.fpcr,
                       got.v[0], got.v[1], got.x, got.nzcv, got.fpsr,
                       want.v[0], want.v[1], want.x, want.nzcv, want.fpsr);
                return 1;
            }
            ++checked;
        }
    }
    printf("PASS %lu emulated flag and rounding instructions match this Mac\n", checked);
}
