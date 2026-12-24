#pragma once
#include "flagm.h"

// Finds FlagM instructions (flagm.h) whose result nobody reads, so that they can become a NOP.
//
// Rosetta 2 keeps the x86 carry inverted and puts a CFINV after most additions and logical operations.
// Usually the next flag-setting instruction overwrites that carry before anything reads it. The search
// follows every path from the instruction and gives up when a path reads one of the flags, leaves the
// window or the page, or reaches an instruction it does not know. From Project Malum (Cam396).
//
// A signal handler that looks at the flags of the interrupted code can see the difference.

#define FLAGS_ALL 15u
#define INSN_NOP 0xd503201fu
#define SITE_WINDOW 512u  // instructions searched, SITE_BEHIND of them before the site
#define SITE_BEHIND 192u
#define SITE_STACK 32u
#define SITE_STEPS 2048u

enum flow { Next, Jump, Either, Stop };
struct flag_use {
    uint32_t reads, writes;  // reads happen first
    enum flow flow;
    int32_t offset;          // in instructions, for Jump and Either
};

static inline uint32_t condition_reads(uint32_t condition) {
    static const uint8_t reads[8] = {FLAG_Z, FLAG_C, FLAG_N, FLAG_V, FLAG_C | FLAG_Z, FLAG_N | FLAG_V,
                                     FLAG_N | FLAG_Z | FLAG_V, 0};
    return reads[(condition >> 1) & 7u];
}

// width bits of w from lsb, as a signed number.
static inline int32_t signed_field(uint32_t w, unsigned lsb, unsigned width) {
    return (int32_t)(w << (32u - lsb - width)) >> (32u - width);
}

static inline uint32_t flagm_writes(uint32_t w) {
    if (w == 0xd500401fu) return FLAG_C;
    if (w == 0xd500403fu || w == 0xd500405fu) return FLAGS_ALL;
    if ((w & 0xffffbc1fu) == 0x3a00080du) return FLAG_N | FLAG_Z | FLAG_V;
    if ((w & 0xffe07c10u) == 0xba000400u) return w & 15u;
    return 0u;
}

static inline int is_flagm(uint32_t w) { return flagm_result(w, 0u, 0u) != FLAGM_NONE; }

static inline struct flag_use flag_use(uint32_t w) {
    const struct flag_use none = {0u, 0u, Next, 0}, all = {0u, FLAGS_ALL, Next, 0}, stop = {0u, 0u, Stop, 0};
    const int sets_flags = (w >> 29) & 1u;

    if (is_flagm(w)) {
        const uint32_t reads = w == 0xd500401fu ? FLAG_C : w == 0xd500403fu ? FLAG_Z | FLAG_C
                             : w == 0xd500405fu ? FLAG_Z | FLAG_C | FLAG_V : 0u;
        return (struct flag_use){reads, flagm_writes(w), Next, 0};
    }
    switch ((w >> 25) & 15u) {
    case 8: case 9:  // data processing, immediate
        switch ((w >> 23) & 7u) {
        case 2: return sets_flags ? all : none;              // ADDS, SUBS
        case 3: return stop;                                 // memory tags, MIN and MAX
        case 4: return (w >> 29 & 3u) == 3u ? all : none;    // ANDS
        default: return none;
        }
    case 10: case 11:  // branches and system
        if ((w & 0xfc000000u) == 0x14000000u) return (struct flag_use){0u, 0u, Jump, signed_field(w, 0, 26)};
        if ((w & 0x7e000000u) == 0x34000000u) return (struct flag_use){0u, 0u, Either, signed_field(w, 5, 19)};
        if ((w & 0x7e000000u) == 0x36000000u) return (struct flag_use){0u, 0u, Either, signed_field(w, 5, 14)};
        if ((w & 0xff000000u) == 0x54000000u)                // B.cond, where conditions 14 and 15 always jump
            return (struct flag_use){condition_reads(w), 0u, (w & 15u) >= 14u ? Jump : Either, signed_field(w, 5, 19)};
        if ((w & 0xffffffe0u) == 0xd53b4200u) return (struct flag_use){FLAGS_ALL, 0u, Next, 0};  // MRS NZCV
        if ((w & 0xffffffe0u) == 0xd51b4200u) return all;                                        // MSR NZCV
        if ((w & 0xffffe01fu) == 0xd503201fu || (w & 0xffd00000u) == 0xd5100000u || (w & 0xffd80000u) == 0xd5080000u)
            return none;                                     // hints, barriers, system registers, cache maintenance
        return stop;
    case 4: case 6: case 12: case 14:  // loads and stores
        return (w & 0x3b200c00u) == 0x19000400u ? stop : none;  // CPY and SET write flags
    case 5: case 13:  // data processing, register
        if ((w & 0x1f000000u) == 0x0a000000u) return (w >> 29 & 3u) == 3u ? all : none;  // ANDS, BICS
        if ((w & 0x1f000000u) == 0x0b000000u) return sets_flags ? all : none;            // ADDS, SUBS
        if ((w & 0x1f000000u) == 0x1b000000u) return none;                               // multiply
        switch ((w >> 21) & 0xffu) {
        case 0xd0:                                           // ADC, SBC
            if (w & 0xfc00u) return stop;
            return (struct flag_use){FLAG_C, sets_flags ? FLAGS_ALL : 0u, Next, 0};
        case 0xd2: return (struct flag_use){condition_reads(w >> 12), FLAGS_ALL, Next, 0};  // CCMP, CCMN
        case 0xd4: return (struct flag_use){condition_reads(w >> 12), 0u, Next, 0};         // CSEL and similar
        case 0xd6: return sets_flags ? all : none;           // one and two operands, SUBPS
        default: return stop;
        }
    case 7: case 15:  // SIMD and floating point
        if ((w & 0xff20fc07u) == 0x1e202000u || (w & 0xfffffc00u) == 0x1e7e0000u) return all;  // FCMP, FJCVTZS
        if ((w & 0xff200c00u) == 0x1e200400u) return (struct flag_use){condition_reads(w >> 12), FLAGS_ALL, Next, 0};
        if ((w & 0xff200c00u) == 0x1e200c00u) return (struct flag_use){condition_reads(w >> 12), 0u, Next, 0};
        return none;
    default: return stop;
    }
}

// Both the x86-64 and the Arm calling convention leave the flags undefined across calls and returns.
// A return is RET. A call is a BL after Rosetta's push of the x86 return address (STR X24, [X4, #-8]!) or
// after a RET, where Rosetta finishes a return that went somewhere else than predicted.
static inline int is_call_boundary(const volatile uint32_t *words, uint32_t at, uint32_t w) {
    if ((w & 0xfffffc1fu) == 0xd65f0000u) return 1;
    if ((w & 0xfc000000u) != 0x94000000u || at == 0u) return 0;
    const uint32_t before = words[at - 1u];
    return before == 0xf81f8c98u || (before & 0xfffffc1fu) == 0xd65f0000u;
}

// Whether words[site], a FlagM instruction, can become a NOP. words is its page of count instructions.
static inline int is_unused_flagm(const volatile uint32_t *words, uint32_t count, uint32_t site) {
    if (!is_flagm(words[site])) return 0;
    const uint32_t first = site > SITE_BEHIND ? site - SITE_BEHIND : 0u;
    const uint32_t end = count - first > SITE_WINDOW ? first + SITE_WINDOW : count;
    uint64_t followed[SITE_WINDOW / 16u];  // for each instruction, the flags already followed from there
    for (unsigned i = 0; i < SITE_WINDOW / 16u; ++i) followed[i] = 0u;
    struct { uint32_t at, flags; } stack[SITE_STACK];
    stack[0].at = site + 1u;
    stack[0].flags = flagm_writes(words[site]);
    unsigned depth = 1, steps = 0;

    while (depth) {
        uint32_t at = stack[--depth].at, flags = stack[depth].flags;
        while (flags) {
            if (at < first || at >= end || ++steps > SITE_STEPS) return 0;
            const unsigned slot = at - first, shift = (slot & 15u) * 4u;
            flags &= ~(uint32_t)(followed[slot >> 4] >> shift) & FLAGS_ALL;
            if (!flags) break;
            followed[slot >> 4] |= (uint64_t)flags << shift;

            const uint32_t w = words[at];
            const struct flag_use use = flag_use(w);
            if (use.flow == Stop) {
                if (is_call_boundary(words, at, w)) break;
                return 0;
            }
            if (use.reads & flags) return 0;
            flags &= ~use.writes;
            if (use.flow == Either && flags) {
                if (depth == SITE_STACK) return 0;
                stack[depth].at = at + (uint32_t)use.offset;
                stack[depth++].flags = flags;
            }
            at += use.flow == Jump ? (uint32_t)use.offset : 1u;
        }
    }
    return 1;
}
