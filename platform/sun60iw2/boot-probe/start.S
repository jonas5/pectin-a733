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
