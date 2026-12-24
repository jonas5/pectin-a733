#pragma once
#include <stdint.h>
#include "../translation/gicv3.h"

/* Allwinner A733 (sun60iw2) early EL1/UART0/GICv3 shim definitions.
 * Unlike BCM2712 (EL2 + GIC-400 + PL011), U-Boot + vendor BL31 hands off
 * at EL1 with GICv3 (0x03400000/0x03460000) and 8250 MMIO32 UART0 (0x02500000).
 */
#define SUN60IW2_UART0_BASE   0x02500000ULL
#define SUN60IW2_GICD_BASE    0x03400000ULL
#define SUN60IW2_GICR_BASE    0x03460000ULL
#define SUN60IW2_GICR_STRIDE  0x20000ULL
#define SUN60IW2_MAX_CPUS     8u
#define SUN60IW2_PSCI_CPU_ON  0xc4000003ULL

static inline uint64_t sun60iw2_read_cntpct(void) {
    uint64_t v;
    __asm__ volatile("isb\nmrs %0, cntvct_el0" : "=r"(v));
    return v;
}

static inline uint64_t sun60iw2_read_cntfrq(void) {
    uint64_t v;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(v));
    return v;
}

static inline void sun60iw2_uart8250_putc(uintptr_t base, uint32_t *stopped, char c) {
    if (__atomic_load_n(stopped, __ATOMIC_RELAXED)) return;
    volatile uint32_t *lsr = (volatile uint32_t *)(base + 0x14u);
    if ((*lsr & (1u << 5)) == 0u) {
        const uint64_t start = sun60iw2_read_cntpct();
        const uint64_t budget = sun60iw2_read_cntfrq() >> 5;
        while ((*lsr & (1u << 5)) == 0u) {
            if (sun60iw2_read_cntpct() - start >= budget) {
                __atomic_store_n(stopped, 1u, __ATOMIC_RELAXED);
                return;
            }
        }
    }
    *(volatile uint32_t *)(base + 0x00u) = (uint32_t)(unsigned char)c;
}
