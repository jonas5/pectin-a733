ENTRY(_start)
SECTIONS {
    . = 0x40080000;
    .text : {
        KEEP(*(.text.head))
        *(.text*)
    }
    .rodata : ALIGN(16) { *(.rodata*) }
    .data : ALIGN(16) { *(.data*) }
    .bss (NOLOAD) : ALIGN(16) {
        __bss_start = .;
        *(.bss*)
        *(COMMON)
        . = ALIGN(16);
        __bss_end = .;
    }
    . = ALIGN(16);
    . += 0x8000; /* 32 KiB stack total (4 KiB x 8 CPUs) */
    __stack_top = .;
    _end = .;
}
