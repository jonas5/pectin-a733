// EL1 side of the fast path test, on QEMU's virt machine with a Cortex-A76 and the MMU off, so that AT
// returns the address it was given. The vector table has platform_el0_sync where the kernel has it.
// xnu_el0_sync stands in for XNU: it saves all registers and calls user_exception in C.
.equ FRAME, 800                         // struct user in fast_path.c

.macro registers op
    \op     x2, x3, [x0, #16]
    \op     x4, x5, [x0, #32]
    \op     x6, x7, [x0, #48]
    \op     x8, x9, [x0, #64]
    \op     x10, x11, [x0, #80]
    \op     x12, x13, [x0, #96]
    \op     x14, x15, [x0, #112]
    \op     x16, x17, [x0, #128]
    \op     x18, x19, [x0, #144]
    \op     x20, x21, [x0, #160]
    \op     x22, x23, [x0, #176]
    \op     x24, x25, [x0, #192]
    \op     x26, x27, [x0, #208]
    \op     x28, x29, [x0, #224]
.endm
.macro vectors op
    add     x1, x0, #288
    \op     q0, q1, [x1], #32
    \op     q2, q3, [x1], #32
    \op     q4, q5, [x1], #32
    \op     q6, q7, [x1], #32
    \op     q8, q9, [x1], #32
    \op     q10, q11, [x1], #32
    \op     q12, q13, [x1], #32
    \op     q14, q15, [x1], #32
    \op     q16, q17, [x1], #32
    \op     q18, q19, [x1], #32
    \op     q20, q21, [x1], #32
    \op     q22, q23, [x1], #32
    \op     q24, q25, [x1], #32
    \op     q26, q27, [x1], #32
    \op     q28, q29, [x1], #32
    \op     q30, q31, [x1], #32
.endm

.text
.global _start
_start:
    ldr     x0, =stack_top
    mov     sp, x0
    ldr     x0, =vector_table
    msr     vbar_el1, x0
    mov     x0, #(3 << 20)
    msr     cpacr_el1, x0
    isb
    bl      test
1:  wfe
    b       1b

.balign 2048
vector_table:
.rept 8
    .balign 128
    b       unexpected
.endr
    .balign 128
    b       platform_el0_sync
.rept 7
    .balign 128
    b       unexpected
.endr
unexpected:
    mrs     x0, esr_el1
    mrs     x1, elr_el1
    bl      unexpected_exception
1:  wfe
    b       1b

.global xnu_el0_sync
xnu_el0_sync:
    sub     sp, sp, #FRAME
    stp     x0, x1, [sp]
    mov     x0, sp
    registers stp
    mrs     x1, elr_el1
    stp     x30, x1, [x0, #240]
    mrs     x1, spsr_el1
    mrs     x2, esr_el1
    stp     x1, x2, [x0, #256]
    mov     x1, #(3 << 20)
    msr     cpacr_el1, x1
    isb
    mrs     x1, fpsr
    mrs     x2, fpcr
    stp     x1, x2, [x0, #272]
    vectors stp
    bl      user_exception              // 0 to resume, 1 to leave run_user
    cbnz    w0, 2f
    mov     x0, sp
    add     sp, sp, #FRAME
    b       enter
2:  ldr     x0, =caller
    ldp     x19, x20, [x0]
    ldp     x21, x22, [x0, #16]
    ldp     x23, x24, [x0, #32]
    ldp     x25, x26, [x0, #48]
    ldp     x27, x28, [x0, #64]
    ldp     x29, x30, [x0, #80]
    ldr     x1, [x0, #96]
    mov     sp, x1
    ret

// void run_user(const struct user *) runs at EL0 until user_exception returns 1.
.global run_user
run_user:
    ldr     x1, =caller
    stp     x19, x20, [x1]
    stp     x21, x22, [x1, #16]
    stp     x23, x24, [x1, #32]
    stp     x25, x26, [x1, #48]
    stp     x27, x28, [x1, #64]
    stp     x29, x30, [x1, #80]
    mov     x2, sp
    str     x2, [x1, #96]
enter:
    vectors ldp
    ldp     x1, x2, [x0, #272]
    msr     fpsr, x1
    msr     fpcr, x2
    ldr     x1, =user_cpacr
    ldr     x1, [x1]
    msr     cpacr_el1, x1
    isb
    ldr     x1, [x0, #248]
    msr     elr_el1, x1
    ldr     x1, [x0, #256]
    msr     spsr_el1, x1
    registers ldp
    ldr     x30, [x0, #240]
    ldp     x0, x1, [x0]
    eret

.bss
.balign 16
caller: .skip 112
.skip 65536
stack_top:
