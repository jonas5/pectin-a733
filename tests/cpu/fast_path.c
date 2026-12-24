// Runs each instruction of the fast path at EL0 with random registers and compares all of them afterwards
// with flagm.h, rounding.h and x86_float.h, which arithmetic.c checks against real instructions. Also checks when the
// fast path has to leave an instruction to XNU.
#include "flagm.h"
#include "kept_sites.h"
#include "rounding.h"
#include "x86_float.h"

struct user { uint64_t x[31], elr, spsr, esr, fpsr, fpcr, v[32][2]; };
_Static_assert(sizeof(struct user) == 800, "frame of fast_path_entry.S");
void run_user(const struct user *user);

// What the fast path reads from the kernel.
uint64_t ptov_table[8][3], real_phys_size, gphys_base, gvirt_base, *pectin_kept_sites;
static uint64_t thread[0x280 / 8], kept[KEPT_SITES];
#define TRANSLATED thread[0x120 / 8]
#define BOUND thread[0x270 / 8]

#define FP_ON   (3u << 20)
#define FP_EL1  (1u << 20)
uint64_t user_cpacr = FP_ON;

static volatile uint32_t code[2] __attribute__((aligned(4096)));
static struct user after;
static unsigned slow, cases, failures;

uint32_t platform_float(uint32_t w, struct float_operands *operands, uint32_t fpcr) {
    return float_registers(w, operands, fpcr, TRANSLATED);
}

void *memcpy(void *to, const void *from, unsigned long size) {
    for (unsigned long i = 0; i < size; ++i) ((volatile char *)to)[i] = ((const char *)from)[i];
    return to;
}
void *memset(void *to, int value, unsigned long size) {
    for (unsigned long i = 0; i < size; ++i) ((volatile char *)to)[i] = (char)value;
    return to;
}

static void print(const char *text) {
    while (*text) *(volatile uint32_t *)0x09000000 = (uint8_t)*text++;
}
static void print_hex(uint64_t value) {
    for (int shift = 60; shift >= 0; shift -= 4) print((char[]){"0123456789abcdef"[(value >> shift) & 15], 0});
    print(" ");
}
void unexpected_exception(uint64_t esr, uint64_t elr) {
    print("FAIL exception ");
    print_hex(esr);
    print_hex(elr);
    print("\n");
}

static void emulate(struct user *user, uint32_t w) {
    const unsigned n = (w >> 5) & 31, d = w & 31;
    const uint32_t nzcv = translated_flagm_result(w, user->spsr >> 28 & 15, n == 31 ? 0 : user->x[n], TRANSLATED);
    user->elr += 4;
    if (nzcv != FLAGM_NONE) {
        user->spsr = (user->spsr & 0x0fffffff) | (uint64_t)nzcv << 28;
        return;
    }
    struct float_operands operands;
    memcpy(operands.vd, user->v[d], 16);
    memcpy(operands.vn, user->v[n], 16);
    memcpy(operands.vm, user->v[w >> 16 & 31], 16);
    const uint32_t result = float_registers(w, &operands, user->fpcr, TRANSLATED);
    user->fpsr |= result >> 8 & 0xff;
    if ((result & 0xff) == ROUNDED_TO_VREG) {
        memcpy(user->v[d], operands.vd, 16);
    } else if ((result & 0xff) == ROUNDED_TO_WREG) {
        if (d != 31) user->x[d] = operands.vd[0];
        user->spsr = (user->spsr & 0x0fffffff) | (uint64_t)(result >> 16) << 30;
    }
}

int user_exception(struct user *user) {
    if (user->esr >> 26 == 0x15) {  // SVC
        after = *user;
        return 1;
    }
    if (user->esr >> 26) unexpected_exception(user->esr, user->elr);
    ++slow;
    emulate(user, code[0]);
    return 0;
}

static uint64_t next(void) {
    static uint64_t state = 0x2545f4914f6cdd1dULL;
    state ^= state << 13;
    state ^= state >> 7;
    state ^= state << 17;
    return state;
}

enum path { Fast, Xnu };

static void check(uint32_t w, enum path path) {
    code[0] = w;
    code[1] = 0xd4000001;  // SVC #0
    __asm__ volatile("dsb sy\nic iallu\ndsb sy\nisb" ::: "memory");
    struct user before;
    for (unsigned i = 0; i < 31; ++i) before.x[i] = next() & 3 ? next() : next() & 0x1ffff;
    for (unsigned i = 0; i < 64; ++i) {
        // Doubles and singles between 2^-4 and 2^67, often whole numbers, or anything.
        const uint64_t r = next() & (next() & 1 ? ~0ULL : ~0ULL << 44);
        before.v[i / 2][i & 1] = i % 3 == 0 ? r : i % 3 == 1 ? (r & ~(0x7ffULL << 52)) | (1019 + r % 71) << 52
            : (r & ~0x7f8000007f800000ULL) | (123 + r % 71) << 23 | (123 + (r >> 8) % 71) << 55;
    }
    before.elr = (uintptr_t)code;
    before.spsr = (next() & 15) << 28;
    before.fpsr = next() & 0x9f;
    before.fpcr = (next() & 7) << 22;
    struct user want = before;
    emulate(&want, w);
    slow = 0;
    run_user(&before);
    ++cases;

    int same = after.elr == want.elr + 4 && after.spsr >> 28 == want.spsr >> 28 && after.fpsr == want.fpsr
        && after.fpcr == want.fpcr && slow == (path == Xnu);
    for (unsigned i = 0; i < 31; ++i) same &= after.x[i] == want.x[i];
    for (unsigned i = 0; i < 64; ++i) same &= after.v[i / 2][i & 1] == want.v[i / 2][i & 1];
    if (!same && failures++ < 10) {
        print("FAIL ");
        print_hex(w);
        print(slow ? "in XNU\n" : "in the fast path\n");
    }
}

static void check_flags(enum path path) {
    check(0xd500401f, path);
    check(0xd500403f, path);
    check(0xd500405f, path);
    for (unsigned i = 0; i < 128; ++i) {
        const uint32_t n = (i & 31) << 5;
        check(0x3a00080d | n, path);
        check(0x3a00480d | n, path);
        check(0xba000400 | (next() & 63) << 15 | n | (next() & 15), path);
    }
}

static void check_rounding(enum path path, unsigned rounds) {
    for (unsigned i = 0; i < 32 * rounds; ++i) {
        const uint32_t registers[2] = {(i & 31) << 5 | (next() & 31), (next() & 31) << 5 | (i & 31)};
        for (unsigned j = 0; j < 2; ++j) {
            const uint32_t r = next(), wide = r & 1;
            check(0x1e7e0000 | registers[j], path);
            check(0x1e284000 | wide << 22 | (r >> 1 & 3) << 15 | registers[j], path);
            check(0x0e21e800 | wide << 22 | (wide | (r >> 1 & 1)) << 30 | (r >> 2 & 1) << 29 | (r >> 3 & 1) << 12 |
                  registers[j], path);
        }
    }
}

static void check_x86(enum path path, unsigned rounds) {
    for (unsigned i = 0; i < 32 * rounds; ++i) {
        const uint32_t wide = (next() & 1) << 22, d = i & 31, n = next() & 31, m = next() & 31;
        for (unsigned opcode = 0; opcode < 6; ++opcode) {
            check(0x9e200800 | wide | opcode << 12 | m << 16 | n << 5 | d, path);
            check(0x9e200800 | wide | opcode << 12 | d << 16 | m << 5 | n, path);
        }
        for (unsigned opcode = 3; opcode < 16; ++opcode)
            if ((0xdf38 >> opcode & 1) && opcode != 4 + (wide >> 22)) check(0x9e204000 | wide | opcode << 15 | d << 5 | d, path);
        check(0x5ea0e400 | wide | d << 16 | n << 5 | d, path);
        check(0x5e20ec00 | wide | d << 16 | n << 5 | d, path);
        check(0x5ea0ec00 | wide | d << 16 | n << 5 | d, path);
    }
}

void test(void) {
    ptov_table[0][0] = ptov_table[0][1] = ptov_table[0][2] = 0x40000000;
    __asm__ volatile("msr tpidr_el1, %0" :: "r"(thread));
    check_flags(Fast);
    check_rounding(Fast, 40);

    // Other undefined instructions, and the reserved form of FRINT32Z.
    check(0x00000000, Xnu);
    check(0x04000000, Xnu);
    for (unsigned r = 0; r < 32; r += 5) check(0x0e61e800 | r << 5 | (31 - r), Xnu);

    // Changed SSE instructions mean nothing outside of translated threads.
    check_x86(Xnu, 1);

    // FP disabled at EL0, or at both levels.
    user_cpacr = 0;
    check_rounding(Xnu, 1);
    check(0xd500401f, Fast);
    user_cpacr = FP_EL1;
    check_rounding(Xnu, 1);
    user_cpacr = FP_ON;

    // A translated thread first has to be bound by the C shim.
    TRANSLATED = 1;
    check_flags(Xnu);
    check_rounding(Xnu, 1);
    check_x86(Xnu, 1);
    BOUND = ~0ULL;
    check_flags(Fast);
    check_rounding(Fast, 1);
    check_x86(Fast, 10);
    TRANSLATED = BOUND = 0;

    // With the driver's table, flag instructions are analyzed by the C shim before they are fast.
    const uint64_t pa = (uintptr_t)code;
    pectin_kept_sites = kept;
    check_flags(Xnu);
    check_rounding(Fast, 1);
    kept[kept_slot(pa) ^ 1] = pa;
    check(0xd500401f, Xnu);
    kept[kept_slot(pa)] = pa;
    check_flags(Fast);

    // Memory outside the direct map, and its second way to look up an address.
    ptov_table[0][2] = 0x1000;
    check(0xd500401f, Xnu);
    ptov_table[0][2] = 0;
    gphys_base = gvirt_base = real_phys_size = 0x40000000;
    check(0xd500401f, Fast);
    check_rounding(Fast, 1);
    real_phys_size = 0x1000;
    check(0xd500401f, Xnu);
    real_phys_size = 0x40000000;
    gvirt_base = 0;
    check(0xd500401f, Xnu);
    print(failures || cases < 1000 ? "FAIL fast path\n" : "PASS fast path for undefined instructions\n");
}
