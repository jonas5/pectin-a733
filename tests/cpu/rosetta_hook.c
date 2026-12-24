// Checks which instructions tools/rosetta/hook.c changes, that the shim knows each marked one, and that the
// replacements give the results of the shim. They run on this Mac, whose default FP mode is the one of the
// Cortex-A76.
#include "x86_float.h"
#include <assert.h>
#include <libkern/OSCacheControl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/ucontext.h>

struct code { uint32_t *data; uint64_t size, capacity; };
void hook(struct code *code, uint32_t w);
void append(struct code *code, uint32_t w);
void append(struct code *code, uint32_t w) {
    assert(code->size + 4 <= code->capacity);
    code->data[code->size / 4] = w;
    code->size += 4;
}

#define FMOV_V31 0x9e6702dfu  // FMOV D31, X22, which makes the hook mark instructions
#define NOP 0xd503201fu
#define AXFLAG 0xd500405fu

static uint32_t next(void) {
    static uint64_t state = 0x2545f4914f6cdd1dULL;
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return (uint32_t)(state >> 16);
}

// The words that the hook appends for w after some others.
static unsigned after(const uint32_t *before, unsigned count, uint32_t w, uint32_t *words) {
    struct code code = {words, 0, 512 * 4};
    for (unsigned i = 0; i < count; ++i) append(&code, before[i]);
    hook(&code, w);
    return (unsigned)(code.size / 4) - count;
}

static uint32_t marked(uint32_t w) {
    uint32_t words[512];
    assert(after((uint32_t[]){FMOV_V31}, 1, w, words) == 1);
    return words[1];
}

// Undefined on every core: the FP groups have no form with bit 31 set, and the comparisons no such opcode.
static uint32_t expected(uint32_t w) {
    const uint32_t d = w & 31, n = w >> 5 & 31, m = w >> 16 & 31, opcode = w >> 15 & 63;
    if ((w & 0xffa00c00) == 0x1e200800 && (w >> 12 & 15) < 6) return w | 1u << 31;
    if ((w & 0xffa07c00) == 0x1e204000 && d == n && d < 16 && opcode < 16 && (0xdf38 >> opcode & 1)) return w | 1u << 31;
    if (d != m || d >= 16) return w;
    if ((w & 0xffa0fc00) == 0x5e20e400) return w | 1u << 23;                          // FCMEQ
    if ((w & 0xff20fc00) == 0x7e20e400) return (w & ~(1u << 29)) | 1u << 11;          // FCMGE, FCMGT
    return w;
}

static unsigned long check_marks(void) {
    unsigned long changed = 0;
    // All instructions of the four groups, and random ones.
    const uint32_t groups[] = {0x1e200000, 0x1e600000, 0x1ea00000, 0x1ee00000, 0x5e200000, 0x5e600000, 0x5ea00000,
                               0x5ee00000, 0x7e200000, 0x7e600000, 0x7ea00000, 0x7ee00000};
    for (unsigned g = 0; g < sizeof groups / sizeof *groups; ++g) {
        for (uint32_t low = 0; low < 1u << 21; ++low) {
            const uint32_t w = groups[g] | low, got = marked(w);
            assert(got == expected(w));
            if (got == w || w >> 10 == 0x1e224000 >> 10 || w >> 10 == 0x1e62c000 >> 10) continue;  // FCVT Sd, Sn or Dd, Dn
            ++changed;
            assert(x86_operation(got) != X86None && x86_operation(w) == X86None);
        }
    }
    for (unsigned i = 0; i < 10000000; ++i) {
        const uint32_t w = next();
        if ((w & 0x3fbffc00) != 0x131a6800) assert(marked(w) == expected(w));
    }
    return changed;
}

static uint32_t last_after(const uint32_t *before, unsigned count, uint32_t w) {
    uint32_t words[512];
    assert(after(before, count, w, words) == 1);
    return words[count];
}

static void check_parity(void) {
    // UBFX W24, W24, #26, #1 after MRS X24, NZCV.
    const uint32_t mrs = 0xd53b4218, read_parity = 0x531a6b18, read_v = 0x531c7318, mov = 0xaa0003f8;
    assert(last_after((uint32_t[]){mrs}, 1, read_parity) == read_v);
    assert(last_after((uint32_t[]){mrs, NOP, NOP, NOP}, 4, read_parity) == read_v);
    assert(last_after((uint32_t[]){mrs, NOP, NOP, NOP, NOP}, 5, read_parity) == read_parity);
    assert(last_after((uint32_t[]){mrs, mov}, 2, read_parity) == read_parity);
    assert(last_after((uint32_t[]){mrs + 1}, 1, read_parity) == read_parity);
    assert(last_after(NULL, 0, read_parity) == read_parity);
    assert(last_after((uint32_t[]){mrs}, 1, 0x935a6b18) == 0x935c7318);  // SBFX X24, X24, #26, #1
    assert(last_after((uint32_t[]){mrs}, 1, 0x531b6f18) == 0x531b6f18);  // bit 27
}

// All registers around the execution of some words.
struct state { uint64_t v[32][2], nzcv, fpsr, fpcr; };
void execute(const uint32_t *entry, struct state *state);
__asm__(".text\n.balign 4\n"
    ".macro all op, base\n"
    ".irp n, 0,1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16,17,18,19,20,21,22,23,24,25,26,27,28,29,30,31\n"
    "\\op q\\n, [\\base, #16*\\n]\n.endr\n.endm\n"
    "_execute:\n"
    "stp x29, x30, [sp, #-112]!\nstp d8, d9, [sp, #16]\nstp d10, d11, [sp, #32]\nstp d12, d13, [sp, #48]\n"
    "stp d14, d15, [sp, #64]\nstp x21, x22, [sp, #80]\nstr x23, [sp, #96]\n"
    "mov x22, x1\nmrs x23, fpcr\nldr x9, [x1, #512]\nldr x10, [x1, #520]\nldr x11, [x1, #528]\n"
    "all ldr, x1\n"
    "msr fpcr, x11\nmsr fpsr, x10\nmsr nzcv, x9\nadr x21, 1f\nbr x0\n"
    "1: mrs x9, nzcv\nmrs x10, fpsr\nmsr fpcr, x23\nstr x9, [x22, #512]\nstr x10, [x22, #520]\n"
    "all str, x22\n"
    "ldp d8, d9, [sp, #16]\nldp d10, d11, [sp, #32]\nldp d12, d13, [sp, #48]\nldp d14, d15, [sp, #64]\n"
    "ldp x21, x22, [sp, #80]\nldr x23, [sp, #96]\nldp x29, x30, [sp], #112\nret\n");
#define LEAVE 0xd61f02a0u  // BR X21

// What the shim does with an instruction. Returns the FPSR flags.
static uint32_t emulate(uint32_t w, uint64_t v[32][2], uint32_t fpcr) {
    const uint64_t *d = v[w & 31], *n = v[w >> 5 & 31], *m = v[w >> 16 & 31];
    struct float_operands operands = {{d[0], d[1]}, {n[0], n[1]}, {m[0], m[1]}};
    const uint32_t result = float_registers(w, &operands, fpcr, 1);
    assert((result & 255) == ROUNDED_TO_VREG);
    memcpy(v[w & 31], operands.vd, 16);
    return result >> 8 & 255;
}

static unsigned long traps;
static void undefined(int number, siginfo_t *info, void *context) {
    (void)number, (void)info;
    mcontext_t state = ((ucontext_t *)context)->uc_mcontext;
    ++traps;
    state->__ns.__fpsr |= emulate(*(uint32_t *)state->__ss.__pc, (uint64_t (*)[2])state->__ns.__v, state->__ns.__fpcr);
    state->__ss.__pc += 4;
}

static uint64_t number(int wide) {
    const struct float_format format = wide ? kDouble : kSingle;
    const unsigned fb = format.fraction;
    const uint64_t bias = (1ULL << (format.exponent - 1)) - 1, bits = (uint64_t)next() << 32 | next();
    const uint64_t sign = bits >> 63 << (fb + format.exponent);
    const uint64_t some = (next() & 1 ? bits : bits & ~0ULL << next() % fb) & ((1ULL << fb) - 1);
    switch (next() % 9) {
    case 0: return sign | (next() & 1 ? 0 : some);                                                   // zero, subnormal
    case 1: return next() & 1 ? sign | (2 * bias + 1) << fb | (next() & 1 ? 0 : some) : sign | some;  // infinity, NaN
    case 2: return sign | next() % (2 * bias + 1) << fb | some;
    case 3: return sign | (bias + 30 + next() % 3) << fb | (next() & 1 ? 0 : some);                   // near 2^31
    case 4: return sign | (bias + 62 + next() % 3) << fb | (next() & 1 ? 0 : some);                   // near 2^63
    case 5: return sign | bias << fb;
    default: return sign | (bias - 3 + next() % 40) << fb | some;
    }
}

static struct state *random_state(int wide) {
    static struct state state;
    static uint64_t pool[2][1 << 18];
    if (!pool[0][0]) {
        for (unsigned i = 0; i < 1 << 18; ++i) pool[0][i] = number(0) | number(0) << 32 | !i, pool[1][i] = number(1);
    }
    memcpy(state.v, pool[wide] + next() % ((1 << 18) - 64), sizeof state.v);
    if (next() % 4 == 0) memcpy(state.v[1], state.v[0], 16);
    state.nzcv = (uint64_t)(next() & 15) << 28;
    state.fpcr = (next() & 3) << 22;
    state.fpsr = 0;
    return &state;
}

static uint32_t *executable;
static const uint32_t *prepare(const uint32_t *before, unsigned count, uint32_t w, unsigned words) {
    struct code code = {executable, 0, 1024};
    pthread_jit_write_protect_np(0);
    for (unsigned i = 0; i < count; ++i) hook(&code, before[i]);
    hook(&code, w);
    assert(code.size / 4 == words + count);
    append(&code, LEAVE);
    pthread_jit_write_protect_np(1);
    sys_icache_invalidate(executable, code.size);
    return executable;
}

static void check_result(uint32_t w, unsigned words, unsigned times) {
    const int rounding = is_rounding(w);
    const uint32_t *entry = prepare(NULL, 0, w, words), mark = rounding ? w : marked(w);
    for (unsigned i = 0; i < times; ++i) {
        const struct state in = *random_state(w >> 22 & 1);
        struct state want = in, got = in;
        want.fpsr = emulate(mark, want.v, (uint32_t)in.fpcr);
        execute(entry, &got);
        // FRINTX also reports "inexact" for results out of range.
        if (rounding && want.fpsr & FPSR_IOC) got.fpsr &= ~(uint64_t)FPSR_IXC | want.fpsr;
        if (memcmp(in.v[30], want.v[30], 32) || memcmp(got.v, want.v, 30 * 16) || got.nzcv != in.nzcv || got.fpsr != want.fpsr) {
            const uint32_t d = w & 31, n = w >> 5 & 31, m = w >> 16 & 31;
            printf("FAIL %08x: n %016llx %016llx m %016llx %016llx\n got %016llx %016llx flags %llx\nwant %016llx %016llx flags %llx\n",
                   w, in.v[n][1], in.v[n][0], in.v[m][1], in.v[m][0], got.v[d][1], got.v[d][0], got.fpsr,
                   want.v[d][1], want.v[d][0], want.fpsr);
            __builtin_trap();
        }
    }
}

static unsigned check_results(void) {
    unsigned forms = 0;
    for (unsigned wide = 0; wide < 2; ++wide) {
        const uint32_t size = wide << 22;
        for (uint32_t opcode = 0; opcode < 6; ++opcode) {
            const uint32_t w = 0x1e200800 | size | opcode << 12;
            const unsigned words = opcode < 4 ? 6 : 3;
            check_result(w | 1 << 16, words, 100000);                    // v0 = v0 op v1
            check_result(w | 1 << 5, words + 1, 50000);                  // v0 = v1 op v0
            check_result(w | 2 | 1 << 16, words + 1, 50000);             // v2 = v0 op v1
            check_result(w | 24 | 24 << 5 | 15 << 16, words, 50000);
            check_result(w | 3 | 3 << 5 | 3 << 16, words, 20000);
            forms += 5;
        }
        for (uint32_t opcode = 3; opcode < 16; ++opcode) {
            if (!(0xdf38 >> opcode & 1) || opcode == 4 + wide) continue;
            check_result(0x1e204000 | size | opcode << 15 | 7 << 5 | 7, opcode == 3 ? 6 : 2, 100000);
            ++forms;
        }
        const uint32_t comparisons[] = {0x5e20e400, 0x7e20e400, 0x7ea0e400};
        for (unsigned i = 0; i < 3; ++i) {
            check_result(comparisons[i] | size | 1 << 5, 2, 100000);     // v0 = v1 op v0
            check_result(comparisons[i] | size, 2, 20000);
            forms += 2;
        }
        for (uint32_t exact = 0; exact < 2; ++exact) {
            for (uint32_t far = 0; far < 2; ++far) {
                for (uint32_t same = 0; same < 2; ++same) {
                    const uint32_t registers = same ? 24 | 24 << 5 : 24 | 1 << 5;
                    check_result(0x1e284000 | size | exact << 15 | far << 16 | registers, 6, 100000);
                    if (!wide && far) continue;
                    const uint32_t vector = 0x0e21e800 | size | exact << 29 | far << 12 | registers;
                    check_result(vector | 1u << 30, wide && !far ? 9 : 6, 100000);
                    if (!wide) check_result(vector, 6, 100000);
                    forms += wide ? 2 : 3;
                }
            }
        }
    }
    // Rosetta doesn't use these.
    uint32_t words[512];
    assert(after(NULL, 0, 0x4e21f800, words) == 1 && words[0] == 0x4e21f800);  // FRINT64Z V0.4S, V0.4S
    assert(after(NULL, 0, 0x0e61e800, words) == 1 && words[0] == 0x0e61e800);  // reserved
    return forms;
}

static void check_comparison_flags(void) {
    const uint32_t compares[] = {0x1e212000, 0x1e612010};  // FCMP S0, S1 and FCMPE D0, D1
    for (unsigned i = 0; i < 2; ++i) {
        for (unsigned j = 0; j < 20000; ++j) {
            const struct state in = *random_state((int)i);
            struct state plain = in, got = in;
            execute(prepare(compares + i, 1, NOP, 1), &plain);
            execute(prepare(compares + i, 1, AXFLAG, 3), &got);
            assert(got.nzcv >> 28 == translated_flagm_result(AXFLAG, (uint32_t)(plain.nzcv >> 28), 0, 1));
            assert(got.fpsr == plain.fpsr && !memcmp(got.v, in.v, sizeof in.v));
        }
    }
    assert(last_after((uint32_t[]){NOP}, 1, AXFLAG) == AXFLAG);
}

// The hook must only see Rosetta's own uses of v30 and v31, not its own.
static void check_borrowing(void) {
    const uint32_t add = 0x1e212800, own[] = {
        add, add | 2, 0x1e214800, 0x1e214802, 0x1e21c000, 0x1e624000, 0x7ea0e420, 0x1e284018, 0x1e684018, 0x1e69c018,
        0x4e21e818, 0x4e61e818, 0x6e61e818, 0x4e61f818};
    uint32_t words[512];
    for (unsigned i = 0; i < sizeof own / sizeof *own; ++i) {
        for (unsigned distance = 0; distance < 3; ++distance) {
            struct code code = {words, 0, sizeof words};
            for (unsigned j = 0; j < 3; ++j) hook(&code, own[i]);
            for (unsigned j = 0; j < distance; ++j) append(&code, NOP);
            uint64_t before = code.size;
            assert(before >= 3 * 8);
            hook(&code, add);
            assert(code.size == before + 6 * 4);
            // The same behind a use by Rosetta.
            code.size = 0;
            hook(&code, own[i]);
            append(&code, FMOV_V31);
            for (unsigned j = 0; j < 2; ++j) hook(&code, own[i]);
            before = code.size;
            hook(&code, add);
            assert(code.size == before + 4);
        }
    }
    const uint32_t uses[] = {
        0x6f00e41f, 0x1e22c31f, 0x6e0407fe, 0x3dc0003f, 0x6d40781e, 0xbd4007de, 0x3d80003f, 0x4eb81f1e, 0x0e040edf, 0x5ea0e41f};
    for (unsigned i = 0; i < sizeof uses / sizeof *uses; ++i) {
        uint32_t before[300] = {uses[i]};
        for (unsigned j = 1; j < 300; ++j) before[j] = NOP;
        assert(after(before, 1, add, words) == 1 && after(before, 256, add, words) == 1 && after(before, 257, add, words) == 6);
    }
    const uint32_t others[] = {0x1e2023c0, 0x9e78001f, 0xf940001e, 0xa9407bfd, 0x4eb81f1d, 0x0e043fdf, 0xaa0003fe};
    for (unsigned i = 0; i < sizeof others / sizeof *others; ++i) assert(after(others + i, 1, add, words) == 6);
}

int main(void) {
    const unsigned long changed = check_marks();
    check_parity();
    check_borrowing();
    executable = mmap(NULL, 16384, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_ANON | MAP_PRIVATE | MAP_JIT, -1, 0);
    assert(executable != MAP_FAILED);
    sigaction(SIGILL, &(struct sigaction){.sa_sigaction = undefined, .sa_flags = SA_SIGINFO}, NULL);
    const unsigned forms = check_results();
    assert(traps);
    check_comparison_flags();
    printf("PASS Rosetta hook marks %lu instructions, and %u replacements match the shim\n", changed, forms);
}
