/* Linux ARM64 Image header so U-Boot booti / extlinux.conf can load it directly. */
.section ".text.head", "ax"
.global _start
_start:
    b       entry                   /* code0 */
    .word   0                       /* code1 */
    .quad   0x00080000              /* text_offset (512 KiB) */
    .quad   _end - _start           /* image_size */
    .quad   0                       /* flags: LE, 4K pages */
    .quad   0                       /* res2 */
    .quad   0                       /* res3 */
    .quad   0                       /* res4 */
    .ascii  "ARM\x64"               /* magic */
    .word   0                       /* res5 */

entry:
    msr     daifset, #0xf
    adrp    x0, __stack_top
    add     x0, x0, :lo12:__stack_top
    mov     sp, x0

    /* Clear .bss */
    adrp    x1, __bss_start
    add     x1, x1, :lo12:__bss_start
    adrp    x2, __bss_end
    add     x2, x2, :lo12:__bss_end
1:  cmp     x1, x2
    b.hs    2f
    str     xzr, [x1], #8
    b       1b
2:
    mov     x0, xzr
    bl      probe_main
3:  wfe
    b       3b

.global secondary_entry
secondary_entry:
    /* x0 = context_id (cpu index 1..7) passed by PSCI CPU_ON */
    msr     daifset, #0xf
    adrp    x1, __stack_top
    add     x1, x1, :lo12:__stack_top
    lsl     x2, x0, #12             /* 4 KiB stack per CPU */
    sub     x1, x1, x2
    mov     sp, x1
    bl      secondary_main
4:  wfe
    b       4b

.macro SAVE_CALLER_REGS
    sub     sp, sp, #(16 * 10)
    stp     x0, x1, [sp, #(16 * 0)]
    stp     x2, x3, [sp, #(16 * 1)]
    stp     x4, x5, [sp, #(16 * 2)]
    stp     x6, x7, [sp, #(16 * 3)]
    stp     x8, x9, [sp, #(16 * 4)]
    stp     x10, x11, [sp, #(16 * 5)]
    stp     x12, x13, [sp, #(16 * 6)]
    stp     x14, x15, [sp, #(16 * 7)]
    stp     x16, x17, [sp, #(16 * 8)]
    stp     x18, x30, [sp, #(16 * 9)]
.endm

.macro RESTORE_CALLER_REGS
    ldp     x0, x1, [sp, #(16 * 0)]
    ldp     x2, x3, [sp, #(16 * 1)]
    ldp     x4, x5, [sp, #(16 * 2)]
    ldp     x6, x7, [sp, #(16 * 3)]
    ldp     x8, x9, [sp, #(16 * 4)]
    ldp     x10, x11, [sp, #(16 * 5)]
    ldp     x12, x13, [sp, #(16 * 6)]
    ldp     x14, x15, [sp, #(16 * 7)]
    ldp     x16, x17, [sp, #(16 * 8)]
    ldp     x18, x30, [sp, #(16 * 9)]
    add     sp, sp, #(16 * 10)
.endm

.balign 2048
.global el1_vectors
el1_vectors:
    /* Current EL with SP0 */
    .balign 128; b unhandled_exc
    .balign 128; b unhandled_exc
    .balign 128; b unhandled_exc
    .balign 128; b unhandled_exc
    /* Current EL with SPx */
    .balign 128; b sync_spx_handler
    .balign 128; b irq_spx_handler
    .balign 128; b unhandled_exc
    .balign 128; b unhandled_exc
    /* Lower EL AArch64 */
    .balign 128; b unhandled_exc
    .balign 128; b unhandled_exc
    .balign 128; b unhandled_exc
    .balign 128; b unhandled_exc
    /* Lower EL AArch32 */
    .balign 128; b unhandled_exc
    .balign 128; b unhandled_exc
    .balign 128; b unhandled_exc
    .balign 128; b unhandled_exc

irq_spx_handler:
    SAVE_CALLER_REGS
    bl      probe_irq_handler
    RESTORE_CALLER_REGS
    eret

sync_spx_handler:
    mrs     x0, esr_el1
    mrs     x1, elr_el1
    mrs     x2, far_el1
    bl      probe_sync_handler
unhandled_exc:
5:  wfe
    b       5b
