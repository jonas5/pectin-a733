// Runs instead of emit_word, the function of Rosetta's translator that appends one Arm instruction to the
// translated code. It replaces instructions that the Cortex-A76 lacks or that need the x86 floating-point
// mode of Apple cores (FEAT_AFP) with a few instructions that do the same.
//
// Rosetta keeps XMM0 to XMM15 in v0 to v15 and uses v24 and up for temporary values. The replacements borrow
// v30, v31 and x30. Rosetta never uses x30 between calls, and v30 and v31 so rarely that the hook looks for
// it. Then it marks the instruction instead: it becomes undefined with the same registers, and the EL1 shim
// emulates it (kernel/translation/x86_float.h). A result that is not a number goes there as well.
//
// The marks are from Project Malum (Cam396).
#include <stdint.h>

struct code { uint32_t *data; uint64_t size, capacity; };

void append(struct code *code, uint32_t w);  // emit_word without the hook
void hook(struct code *code, uint32_t w);

#define MASK 30u
#define RESULT 31u
#define ZERO 31u
#define LINK 30u
#define WIDE (1u << 22)
#define MARK (1u << 31)
#define SEARCH 256u  // instructions to look back for a use of v30 or v31

// INS Vd.S[0], V31.S[0] or Vd.D[0], V31.D[0]. Bit 11 has no effect. It tells these from Rosetta's own.
#define INSERT 0x6e000fe0u
static inline int is_insert(uint32_t w) { return (w & 0xfff3ffe0u) == INSERT; }

static inline uint32_t registers(uint32_t d, uint32_t n, uint32_t m) { return m << 16 | n << 5 | d; }

static inline int is_arithmetic(uint32_t w) {  // FMUL FDIV FADD FSUB FMAX FMIN
    return (w & 0xffa00c00u) == 0x1e200800u && (w >> 12 & 15u) <= 5u;
}

static inline int is_unary(uint32_t w) {  // FSQRT FCVT FRINTN/P/M/Z/A/X/I
    return (w & 0xffa07c00u) == 0x1e204000u && (w >> 15 & 63u) <= 15u && (0xdf38u >> (w >> 15 & 15u) & 1u);
}

// Whether an instruction may use v30 or v31 as the register that it loads, stores or writes.
static inline int uses_borrowed(uint32_t w) {
    if ((w & 0x0e000000u) == 0x0c000000u)  // loads and stores of FP registers
        return (w & 31u) >= MASK || ((w & 0x38000000u) == 0x28000000u && (w >> 10 & 31u) >= MASK);
    if ((w & 0x0e000000u) != 0x0e000000u || (w & 31u) < MASK) return 0;
    const uint32_t opcode = w >> 16 & 7u;
    const int converts = (w & 0x5f20fc00u) == 0x1e200000u;
    if (converts && opcode != 2u && opcode != 3u && opcode != 7u) return 0;  // to a general register
    if ((w & 0xbfe0fc00u) == 0x0e003c00u) return 0;                          // UMOV, the same
    return (w >> 5 & 31u) != LINK || !(converts || (w & 0xffe0fc00u) == 0x4e000c00u);  // from x30, below
}

static int can_borrow(const struct code *code) {
    uint64_t i = code->size / 4u;
    const uint64_t first = i > SEARCH ? i - SEARCH : 0u;
    while (i > first) {
        const uint32_t w = code->data[--i];
        // Skip the replacements that the hook made before.
        if (is_insert(w)) {
            if (code->data[i - 1u] >> 10 == (0x4ea01c00u >> 10 | (code->data[i - 1u] >> 16 & 31u) << 6)) --i;  // MOV
            const uint32_t before = code->data[i - 1u];
            i -= is_arithmetic(before & ~MARK) || is_unary(before & ~MARK) ? (before & MARK ? 5u : 1u)
               : (before & 0xffe0fc00u) == 0x2e601c00u ? 2u : 1u;
        } else if ((w & 0xbfffffe0u) == (0x2ee01c00u | registers(0, RESULT, MASK))) {
            while ((code->data[i] & 0x7fbffc1fu) != (0x1e380000u | ZERO) &&
                   (code->data[i] & 0xbfbffc1fu) != (0x0ea1b800u | RESULT)) --i;
        } else if (uses_borrowed(w)) {
            return 0;
        }
    }
    return 1;
}

static void insert(struct code *code, uint32_t d, uint32_t wide) {
    append(code, INSERT | (wide ? 8u : 4u) << 16 | d);
}

// Puts the result of w into v31. The shim makes the NaN that x86 would.
static void append_checked(struct code *code, uint32_t w) {
    append(code, w | RESULT);
    append(code, 0x5e20e400u | (w & WIDE) | registers(MASK, RESULT, RESULT));  // FCMEQ, 0 for NaN
    append(code, 0x1e260000u | registers(LINK, MASK, 0));                      // FMOV W30, S30
    append(code, 0x37000000u | 2u << 5 | LINK);                                // TBNZ W30, #0, .+8
    append(code, w | RESULT | MARK);
}

static void append_arithmetic(struct code *code, uint32_t w) {
    const uint32_t d = w & 31u, n = w >> 5 & 31u, m = w >> 16 & 31u, wide = w & WIDE, opcode = w >> 12 & 15u;
    if (opcode < 4u) {
        append_checked(code, w & ~31u);
    } else {  // x86 returns the second operand unless the comparison is true
        append(code, 0x7ea0e400u | wide | (opcode == 4u ? registers(RESULT, n, m) : registers(RESULT, m, n)));  // FCMGT
        append(code, 0x2e601c00u | registers(RESULT, n, m));                                                    // BSL
    }
    if (d != n) append(code, 0x4ea01c00u | registers(d, n, n));  // MOV
    insert(code, d, wide);
}

// FRINT32 and FRINT64 (FEAT_FRINTTS): round, and give -2^31 or -2^63 for NaN and results out of range.
static int append_rounding(struct code *code, uint32_t w) {
    const uint32_t d = w & 31u, n = w >> 5 & 31u, wide = w & WIDE;
    const int vector = (w & 0x9fbfec00u) == 0x0e21e800u;
    const uint32_t q = vector ? w & 1u << 30 : 0u;
    const uint32_t exact = w >> (vector ? 29 : 15) & 1u, far = w >> (vector ? 12 : 16) & 1u;
    if (vector && (wide ? !q : far)) return 0;

    // FCVTZS sets the exception flags. Its result is not used. FRINTZ or FRINTX rounds.
    const uint32_t round = vector ? (exact ? 0x2e219800u : 0x0ea19800u) | q | wide : (exact ? 0x1e274000u : 0x1e25c000u) | wide;
    const uint32_t from = exact ? d : n, convert = 0x1e380000u | far << 31 | wide | ZERO;
    if (exact) append(code, round | registers(d, n, 0));
    if (vector && wide && !far) {
        append(code, convert | from << 5);
        append(code, 0x4e183c00u | registers(LINK, from, 0));      // MOV X30, Vn.D[1]
        append(code, 0x9e670000u | registers(RESULT, LINK, 0));    // FMOV D31, X30
        append(code, convert | RESULT << 5);
    } else {
        append(code, (vector ? 0x0ea1b800u | q | wide | RESULT : convert) | from << 5);
    }
    if (!exact) append(code, round | registers(d, n, 0));

    // The limit, and whether its magnitude is above the result's.
    append(code, wide ? 0xd2e00000u | (far ? 0xc3e0u : 0xc1e0u) << 5 | LINK : 0x52a00000u | (far ? 0xdf00u : 0xcf00u) << 5 | LINK);
    if (vector) append(code, (wide ? 0x4e080c00u : 0x4e040c00u) | registers(RESULT, LINK, 0));     // DUP
    else append(code, (wide ? 0x9e670000u : 0x1e270000u) | registers(RESULT, LINK, 0));            // FMOV
    append(code, (vector ? 0x2ea0ec00u | q : 0x7ea0ec00u) | wide | registers(MASK, RESULT, d));    // FACGT
    append(code, 0x2ee01c00u | q | registers(d, RESULT, MASK));                                    // BIF
    return 1;
}

// UBFX or SBFX of bit 26 after MRS NZCV reads the x86 parity flag, which only Apple cores have there.
// Reads bit 28 (V) instead, which means "unordered" after an FP comparison, see AXFLAG below.
static uint32_t with_parity(const struct code *code, uint32_t w) {
    const uint32_t status = 0xd53b4200u | (w >> 5 & 31u);  // MRS Xn, NZCV
    const uint64_t count = code->size / 4u;
    for (uint64_t back = 1; back <= 4u && back <= count; ++back) {
        const uint32_t before = code->data[count - back];
        if (before == status) return w + 0x00020800u;      // both bit positions from 26 to 28
        if (((before ^ status) & 31u) == 0u) return w;     // something else wrote the register
    }
    return w;
}

void hook(struct code *code, uint32_t w) {
    const uint32_t d = w & 31u, n = w >> 5 & 31u, m = w >> 16 & 31u, wide = w & WIDE;
    if (is_arithmetic(w)) {
        if (d < MASK && n < MASK && m < MASK && can_borrow(code)) append_arithmetic(code, w);
        else append(code, w | MARK);
        return;
    }

    // An instruction with one input, or a comparison, only has to keep the upper part of its destination
    // when it writes over an XMM register in place.
    if (is_unary(w) && d == n && d < 16u) {
        const uint32_t opcode = w >> 15 & 15u;
        if (!can_borrow(code)) {
            append(code, w | MARK);
            return;
        }
        if (opcode == 3u) append_checked(code, w & ~31u);
        else append(code, w | RESULT);
        insert(code, d, opcode == 4u ? 0u : opcode == 5u ? 1u : wide);
        return;
    }
    if ((w & 0xdf20fc00u) == 0x5e20e400u && d == m && d < 16u && (w >> 29 & 1u || !(w >> 23 & 1u))) {  // FCMEQ FCMGE FCMGT
        if (n < MASK && can_borrow(code)) {
            append(code, w | RESULT);
            insert(code, d, wide);
        } else {
            append(code, w >> 29 & 1u ? (w & ~(1u << 29)) | 1u << 11 : w | 1u << 23);
        }
        return;
    }

    if (((w & 0xffbe7c00u) == 0x1e284000u || (w & 0x9fbfec00u) == 0x0e21e800u) && d < MASK && n < MASK &&
        can_borrow(code) && append_rounding(code, w)) return;

    // AXFLAG (FEAT_FlagM2) follows each FCMP. V stays set for "unordered".
    if (w == 0xd500405fu && code->size >= 4u && (code->data[code->size / 4u - 1u] & 0xff20fc07u) == 0x1e202000u) {
        append(code, 0x9a9f17feu);  // CSET X30, EQ             equal 1, greater 0
        append(code, 0xda9eb3feu);  // CSINV X30, XZR, X30, LT  equal -2, greater -1, less 0
        append(code, 0xba427bc5u);  // CCMN X30, #2, #5, VC
        return;
    }
    if ((w & 0x3fbffc00u) == 0x131a6800u) w = with_parity(code, w);
    append(code, w);
}
