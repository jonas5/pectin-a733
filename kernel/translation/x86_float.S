// uint32_t x86_run(operation, wide, uint64_t v[2], fpcr), see x86_float.h. The Cortex-A76 detects
// underflow before rounding and x86 after it, so the underflow flag can differ next to the smallest
// normal number.
.macro table_entry code_s, code_d
    .balign 16
    \code_s
    b       1f
    .balign 16
    \code_d
    b       1f
.endm
.macro two op
    table_entry "\op s0, s0, s1", "\op d0, d0, d1"
.endm
.macro one op
    table_entry "\op s0, s0", "\op d0, d0"
.endm
.macro pick condition                   // the second operand unless the comparison is true
    .balign 16
    fcmpe   s0, s1
    fcsel   s0, s0, s1, \condition
    b       1f
    .balign 16
    fcmpe   d0, d1
    fcsel   d0, d0, d1, \condition
    b       1f
.endm

.text
.balign 16
.global x86_run, _x86_run
x86_run:
_x86_run:
    stp     q0, q1, [sp, #-32]!
    mrs     x4, fpsr
    mrs     x5, fpcr
    msr     fpcr, x3
    msr     fpsr, xzr
    ldp     d0, d1, [x2]
    adr     x6, 2f
    add     w0, w1, w0, lsl #1
    add     x6, x6, w0, uxtw #4
    br      x6
    .balign 16
2:  two fmul
    two fdiv
    two fadd
    two fsub
    pick gt
    pick mi
    .rept 5                             // 6 and 7, and opcodes 0 to 2
    one fmov
    .endr
    one fsqrt                           // 3
    table_entry "fcvt s0, d0", "fcvt s0, d0"
    table_entry "fcvt d0, s0", "fcvt d0, s0"
    .rept 2
    one fmov
    .endr
    one frintn                          // 8
    one frintp
    one frintm
    one frintz
    one frinta
    one fmov
    one frintx                          // 14
    one frinti
    two fcmeq
    two fcmge
    two fcmgt
1:  str     d0, [x2]
    mrs     x0, fpsr
    msr     fpcr, x5
    msr     fpsr, x4
    ldp     q0, q1, [sp], #32
    and     w0, w0, #0x1f
    ret
