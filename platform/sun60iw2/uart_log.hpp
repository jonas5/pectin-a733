#pragma once
// Early 8250 MMIO32 UART0 (0x02500000, reg-shift=2) diagnostics for Allwinner A733.
#include <stdint.h>
#include <stddef.h>
#include "sun60iw2_hw.hpp"

namespace pectin::uartlog {

inline constexpr uint32_t kUartThr = 0x00u;
inline constexpr uint32_t kUartLsr = 0x14u;
inline constexpr uint32_t kUartLsrThre = 1u << 5;

inline void early_putc(char c, volatile uint32_t *base =
    reinterpret_cast<volatile uint32_t *>(sun60iw2::kUart0Base)) noexcept {
    if (c == '\n') early_putc('\r', base);
    uint64_t start, now, freq;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
    __asm__ volatile("isb\nmrs %0, cntvct_el0" : "=r"(start));
    while ((base[kUartLsr / 4] & kUartLsrThre) == 0) {
        __asm__ volatile("mrs %0, cntvct_el0" : "=r"(now));
        if (now - start >= (freq >> 7)) return;
    }
    base[kUartThr / 4] = static_cast<uint32_t>(static_cast<unsigned char>(c));
}

inline void early_puts(const char *s) noexcept {
    if (!s) return;
    while (*s) early_putc(*s++);
}

} // namespace pectin::uartlog
