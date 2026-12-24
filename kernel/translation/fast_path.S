// Shortcut in front of XNU's handler for synchronous exceptions from EL0. It emulates the instructions
// that trap most, without XNU's full save and restore of all registers, which takes about 1100 cycles:
//   FEAT_FlagM and FlagM2, which Rosetta 2 puts after most flag-setting x86 instructions (flagm.h)
//   FJCVTZS and FRINT32/64, which JavaScript engines use to convert numbers (rounding.h)
//   scalar SSE instructions of x86_64 programs (x86_float.h)
// Everything else continues in XNU with all registers and SP_EL1 as they were. The C shim emulates the
// same instructions when this path leaves them to it. From Project Malum (Cam396).
//
// All exceptions stay masked. The FP registers still hold EL0's values, so they are read and written in
// place. x0 to x7 are saved below SP_EL1, and before the call into C also the other registers it may use.

.equ THREAD_TRANSLATED_OFF, 0x120
.equ THREAD_BOUND_PROCESSOR_OFF, 0x270
.equ KEPT_SITE_MASK, 0x3fff             // KEPT_SITES - 1 (kept_sites.h)
.equ ROUNDED_TO_WREG, 2                 // rounding.h
.equ FP_FRAME, 144                      // struct float_operands, x8 to x17, x30, instruction

.text
.balign 64
.global platform_el0_sync
platform_el0_sync:
    stp     x0, x1, [sp, #-64]!
    mrs     x0, esr_el1
    lsr     w0, w0, #26
    cbnz    w0, .Lxnu_x01               // not an undefined instruction
    stp     x2, x3, [sp, #16]
    stp     x4, x5, [sp, #32]
    stp     x6, x7, [sp, #48]

    mrs     x1, tpidr_el1
    ldr     x2, [x1, #THREAD_TRANSLATED_OFF]
    tbz     x2, #0, 1f
    ldr     x2, [x1, #THREAD_BOUND_PROCESSOR_OFF]
    cbz     x2, .Lxnu                   // the C shim has to bind it to its CPU first
1:  mrs     x1, spsr_el1
    tbnz    x1, #21, .Lxnu              // single step
    tst     x1, #0x1f
    b.ne    .Lxnu                       // not AArch64 EL0
    mrs     x2, elr_el1
    tst     x2, #3
    b.ne    .Lxnu
    at      s1e1r, x2                   // works for execute-only pages too
    isb
    mrs     x3, par_el1
    tbnz    x3, #0, .Lxnu
    and     x3, x3, #0x0000fffffffff000
    bfxil   x3, x2, #0, #12             // physical address of the instruction

    // x4 = phystokv(x3): eight {physical, virtual, length} ranges, then the main one.
    adrp    x0, ptov_table
    add     x0, x0, #:lo12:ptov_table
    add     x5, x0, #(8 * 24)
2:  ldr     x6, [x0, #16]
    cbz     x6, 4f
    ldp     x7, x4, [x0]
    sub     x7, x3, x7
    cmp     x7, x6
    b.lo    3f
    add     x0, x0, #24
    cmp     x0, x5
    b.lo    2b
    b       4f
3:  add     x4, x4, x7
    b       5f
4:  adrp    x0, gphys_base
    ldr     x7, [x0, #:lo12:gphys_base]
    adrp    x0, real_phys_size
    ldr     x6, [x0, #:lo12:real_phys_size]
    sub     x7, x3, x7
    cmp     x7, x6
    b.hs    .Lxnu
    adrp    x0, gvirt_base
    ldr     x4, [x0, #:lo12:gvirt_base]
    cbz     x4, .Lxnu
    add     x4, x4, x7
5:  ldr     w4, [x4]

    // From here on: x1 = SPSR_EL1, x2 = ELR_EL1, x3 = physical address, w4 = instruction.
    ldr     w6, =0x3f200000             // scalar FP, rounding or changed by tools/rosetta
    ldr     w7, =0x1e200000
    and     w5, w4, w6
    cmp     w5, w7
    b.eq    .Lfloat
    ldr     w6, =0x9fbfec00             // FRINT32/64, vector
    ldr     w7, =0x0e21e800
    and     w5, w4, w6
    cmp     w5, w7
    b.eq    .Lfloat

    // Flag instructions the C shim has not seen yet go there, because it can turn many of them into a NOP.
    adrp    x0, pectin_kept_sites
    ldr     x7, [x0, #:lo12:pectin_kept_sites]
    cbz     x7, 6f
    lsr     x5, x3, #2
    eor     x5, x5, x3, lsr #16
    and     x5, x5, #KEPT_SITE_MASK
    ldr     x6, [x7, x5, lsl #3]
    cmp     x6, x3
    b.ne    .Lxnu
6:  ldr     w5, =0xd500401f
    cmp     w4, w5
    b.eq    .Lcfinv
    add     w5, w5, #0x20
    cmp     w4, w5
    b.eq    .Lxaflag
    add     w5, w5, #0x20
    cmp     w4, w5
    b.eq    .Laxflag
    ldr     w6, =0xffffbc1f
    ldr     w7, =0x3a00080d
    and     w5, w4, w6
    cmp     w5, w7
    b.eq    .Lsetf
    ldr     w6, =0xffe07c10
    ldr     w7, =0xba000400
    and     w5, w4, w6
    cmp     w5, w7
    b.ne    .Lxnu

    // RMIF Xn, #shift, #mask
    adr     x0, 7f
    b       .Lread_xn
7:  ubfx    w6, w4, #15, #6
    ror     x5, x5, x6
    and     w4, w4, #15
    ubfx    w6, w1, #28, #4
    bic     w6, w6, w4
    and     w5, w5, w4
    orr     w6, w6, w5
    bfi     x1, x6, #28, #4
    b       .Ldone

.Lcfinv:
    eor     x1, x1, #(1 << 29)
    b       .Ldone

.Lxaflag:                               // N = !C & !Z, Z = Z & C, C = C | Z, V = !C & Z
    ubfx    w6, w1, #29, #1
    ubfx    w7, w1, #30, #1
    orr     w5, w6, w7
    eor     w0, w5, #1
    bfi     x1, x0, #31, #1
    and     w0, w6, w7
    bfi     x1, x0, #30, #1
    bfi     x1, x5, #29, #1
    bic     w0, w7, w6
    bfi     x1, x0, #28, #1
    b       .Ldone

.Laxflag:                               // N = 0, Z = Z | V, C = C & !V, V = 0
    ubfx    w5, w1, #28, #1
    ubfx    w6, w1, #29, #1
    ubfx    w7, w1, #30, #1
    orr     w7, w7, w5
    bic     w6, w6, w5
    bfi     x1, xzr, #28, #4
    bfi     x1, x7, #30, #1
    bfi     x1, x6, #29, #1
    mrs     x0, tpidr_el1
    ldr     x0, [x0, #THREAD_TRANSLATED_OFF]
    and     w0, w0, w5                  // translated_flagm_result
    bfi     x1, x0, #28, #1
    b       .Ldone

.Lsetf:                                 // N, Z and V from a byte (SETF8) or halfword (SETF16)
    adr     x0, 8f
    b       .Lread_xn
8:  tbnz    w4, #14, 9f
    lsl     w5, w5, #8
9:  ubfx    w6, w5, #15, #1
    ubfx    w7, w5, #16, #1
    eor     w7, w7, w6
    tst     w5, #0xffff
    cset    w0, eq
    bfi     x1, x6, #31, #1
    bfi     x1, x0, #30, #1
    bfi     x1, x7, #28, #1

.Ldone:
    msr     spsr_el1, x1
    add     x2, x2, #4
    msr     elr_el1, x2
    ldp     x2, x3, [sp, #16]
    ldp     x4, x5, [sp, #32]
    ldp     x6, x7, [sp, #48]
    ldp     x0, x1, [sp], #64
    eret
    dsb     nsh
    isb

.Lxnu:
    ldp     x2, x3, [sp, #16]
    ldp     x4, x5, [sp, #32]
    ldp     x6, x7, [sp, #48]
.Lxnu_x01:
    ldp     x0, x1, [sp], #64
    b       xnu_el0_sync

.Lfloat:
    mrs     x0, cpacr_el1
    ubfx    x0, x0, #20, #2
    cmp     x0, #3
    b.ne    .Lxnu                       // FP is off at EL0 or EL1
    sub     sp, sp, #FP_FRAME
    stp     x8, x9, [sp, #48]
    stp     x10, x11, [sp, #64]
    stp     x12, x13, [sp, #80]
    stp     x14, x15, [sp, #96]
    stp     x16, x17, [sp, #112]
    stp     x30, x4, [sp, #128]
    mov     x7, sp
    and     w5, w4, #31
    adr     x0, 10f
    b       .Lread_v
10: ubfx    w5, w4, #5, #5
    adr     x0, 15f
    b       .Lread_v
15: ubfx    w5, w4, #16, #5
    adr     x0, 16f
    b       .Lread_v
16: mov     w0, w4
    mov     x1, sp
    mrs     x2, fpcr
    bl      platform_float
    ldp     x8, x9, [sp, #48]
    ldp     x10, x11, [sp, #64]
    ldp     x12, x13, [sp, #80]
    ldp     x14, x15, [sp, #96]
    ldp     x16, x17, [sp, #112]
    ldp     x30, x4, [sp, #128]
    ands    w5, w0, #0xff
    b.eq    .Lreserved
    ubfx    w6, w0, #8, #8
    mrs     x7, fpsr
    orr     x7, x7, x6
    msr     fpsr, x7
    mrs     x1, spsr_el1
    mrs     x2, elr_el1
    cmp     w5, #ROUNDED_TO_WREG
    b.eq    11f
    and     w5, w4, #31
    adr     x6, .Lwrite_vd
    add     x6, x6, x5, lsl #3
    br      x6
.Lwrite_vd:
.irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
    ldr     q\n, [sp]
    b       12f
.endr
11: ubfx    w6, w0, #16, #1             // FJCVTZS sets NZCV to 0Z00
    bfi     x1, xzr, #28, #4
    bfi     x1, x6, #30, #1
    ldr     x5, [sp]
    add     sp, sp, #FP_FRAME
    and     w6, w4, #31
    b       .Lwrite_xd
12: add     sp, sp, #FP_FRAME
    b       .Ldone
.Lreserved:
    add     sp, sp, #FP_FRAME
    b       .Lxnu

// x5 = Xn of the instruction in w4, with 31 as zero. Returns to x0. Changes x6.
.Lread_xn:
    ubfx    w5, w4, #5, #5
    adr     x6, 13f
    add     x6, x6, x5, lsl #3
    br      x6
13:
.irp n, 0, 1, 2, 3, 4, 5, 6, 7
    ldr     x5, [sp, #(8 * \n)]
    br      x0
.endr
.irp n, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30
    mov     x5, x\n
    br      x0
.endr
    mov     x5, xzr
    br      x0

// Stores Vn, n in x5, at x7 and advances x7. Returns to x0. Changes x6.
.Lread_v:
    adr     x6, 17f
    add     x6, x6, x5, lsl #3
    br      x6
17:
.irp n, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31
    str     q\n, [x7], #16
    br      x0
.endr

// Xd = x5 for the destination in x6, with 31 as nothing. Changes x0.
.Lwrite_xd:
    adr     x0, 14f
    add     x0, x0, x6, lsl #3
    br      x0
14:
.irp n, 0, 1, 2, 3, 4, 5, 6, 7
    str     x5, [sp, #(8 * \n)]
    b       .Ldone
.endr
.irp n, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30
    mov     x\n, x5
    b       .Ldone
.endr
    b       .Ldone
