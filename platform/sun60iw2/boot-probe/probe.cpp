#include <stdint.h>
#include "../sun60iw2_hw.hpp"
#include "../uart_log.hpp"
#include "../platform.hpp"
#include "../../../kernel/translation/gicv3.h"

namespace {

void put_hex64(uint64_t v) noexcept {
    pectin::uartlog::early_puts("0x");
    for (int shift = 60; shift >= 0; shift -= 4) {
        const unsigned nib = static_cast<unsigned>((v >> shift) & 0xfu);
        pectin::uartlog::early_putc(static_cast<char>(nib < 10 ? '0' + nib : 'a' + nib - 10));
    }
}

void put_kv(const char *label, uint64_t val) noexcept {
    pectin::uartlog::early_puts(label);
    put_hex64(val);
    pectin::uartlog::early_putc('\n');
}

} // namespace

extern "C" void probe_main(uint64_t fdt_pa) noexcept {
    using namespace pectin::sun60iw2;
    using namespace pectin::uartlog;

    early_puts("\n=== Pectin-A733 sun60iw2 Bare-Metal Boot Probe ===\n");

    uint64_t cur_el = 0, mpidr = 0, cntfrq = 0;
    asm volatile("mrs %0, CurrentEL" : "=r"(cur_el));
    asm volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    asm volatile("mrs %0, cntfrq_el0" : "=r"(cntfrq));

    put_kv("CurrentEL : ", (cur_el >> 2) & 3u);
    put_kv("MPIDR_EL1 : ", mpidr);
    put_kv("CNTFRQ_EL0: ", cntfrq);
    put_kv("FDT PA    : ", fdt_pa);

    auto *gicd = reinterpret_cast<GicRegisterBank>(kGicdBase);
    auto *gicr = reinterpret_cast<GicRegisterBank>(kGicrBase);
    put_kv("GICD_IIDR : ", gicd[2]);
    put_kv("GICD_TYPER: ", gicd[1]);
    put_kv("GICR_IIDR : ", gicr[1]);

    if (((cur_el >> 2) & 3u) == 1u) {
        gicv3_shared_init(gicd, 256);
        gicv3_cpu_init(gicr);
        early_puts("GICv3 EL1 init: OK\n");
    } else {
        early_puts("Booted at EL2 (ready for hypervisor/shim setup)\n");
    }

    early_puts("[PASS] sun60iw2 UART0 + GICv3 probe complete.\n");
}
