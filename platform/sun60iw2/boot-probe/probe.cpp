#include <stdint.h>
#include "../sun60iw2_hw.hpp"
#include "../uart_log.hpp"
#include "../platform.hpp"
#include "../../../kernel/translation/gicv3.h"

extern "C" void secondary_entry(void);
extern "C" char el1_vectors[];

namespace {

constexpr uint64_t kFbBase = 0xff7f7000ULL;
constexpr uint32_t kFbWidth = 1920u;
constexpr uint32_t kFbHeight = 1080u;
constexpr uint64_t kPsciCpuOn = 0xc4000003ULL;

volatile uint32_t g_cpu_online[pectin::sun60iw2::kCpuCount]{};
volatile uint32_t g_cpu_midr[pectin::sun60iw2::kCpuCount]{};
volatile uint32_t g_timer_irqs = 0;
volatile uint32_t g_last_irq = 0;

alignas(4096) uint64_t g_l1_pt[512]{};

int64_t psci_cpu_on(uint64_t target_mpidr, uint64_t entry_pa, uint64_t ctx) noexcept {
    register uint64_t x0 asm("x0") = kPsciCpuOn;
    register uint64_t x1 asm("x1") = target_mpidr;
    register uint64_t x2 asm("x2") = entry_pa;
    register uint64_t x3 asm("x3") = ctx;
    asm volatile("smc #0" : "+r"(x0) : "r"(x1), "r"(x2), "r"(x3) : "memory");
    return static_cast<int64_t>(x0);
}

void put_hex32(uint32_t v) noexcept {
    pectin::uartlog::early_puts("0x");
    for (int shift = 28; shift >= 0; shift -= 4) {
        const unsigned nib = static_cast<unsigned>((v >> shift) & 0xfu);
        pectin::uartlog::early_putc(static_cast<char>(nib < 10 ? '0' + nib : 'a' + nib - 10));
    }
}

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

void paint_fb_status(uint32_t online_mask, bool irq_ok, bool mmu_ok) noexcept {
    auto *fb = reinterpret_cast<volatile uint32_t *>(kFbBase);
    // Deep slate banner + 8 CPU blocks + [9] IRQ block (cyan/red) + [10] MMU block (blue/red)
    for (uint32_t y = 0; y < 120; ++y) {
        volatile uint32_t *row = fb + y * kFbWidth;
        for (uint32_t x = 0; x < kFbWidth; ++x) {
            uint32_t color = 0x00182430u;
            if (y >= 24 && y < 96 && x >= 40 && x < 40 + 10 * 120) {
                uint32_t idx = (x - 40) / 120;
                uint32_t off = (x - 40) % 120;
                if (off < 96) {
                    if (idx < 8) {
                        bool up = (online_mask & (1u << idx)) != 0;
                        color = up ? (idx >= 6 ? 0x002ecc71u : 0x0027ae60u) : 0x00c0392bu;
                    } else if (idx == 8) {
                        color = irq_ok ? 0x0000bcd4u : 0x00c0392bu;
                    } else if (idx == 9) {
                        color = mmu_ok ? 0x003498dbu : 0x00c0392bu;
                    }
                }
            }
            row[x] = color;
        }
    }
    asm volatile("dsb sy" ::: "memory");
}

bool test_timer_irq(uint64_t cntfrq) noexcept {
    uint64_t vbar = reinterpret_cast<uint64_t>(&el1_vectors);
    asm volatile("msr vbar_el1, %0\nisb" :: "r"(vbar));

    g_timer_irqs = 0;
    g_last_irq = 0;

    // Arm EL1 Virtual Timer for ~10 ms (PPI 27)
    uint64_t tval = cntfrq / 100u;
    uint64_t ctl = 1u;
    asm volatile("msr cntv_tval_el0, %0\n"
                 "msr cntv_ctl_el0, %1\n"
                 "isb" :: "r"(tval), "r"(ctl) : "memory");

    // Unmask IRQ (DAIF.I = 0)
    asm volatile("msr daifclr, #2\nisb" ::: "memory");

    uint64_t start = 0, now = 0;
    asm volatile("mrs %0, cntvct_el0" : "=r"(start));
    while (g_timer_irqs == 0) {
        asm volatile("mrs %0, cntvct_el0" : "=r"(now));
        if (now - start > cntfrq / 5u) break; // 200 ms timeout
        asm volatile("wfi" ::: "memory");
    }

    asm volatile("msr daifset, #2\nisb" ::: "memory");
    uint64_t zero = 0;
    asm volatile("msr cntv_ctl_el0, %0\nisb" :: "r"(zero));

    return (g_timer_irqs >= 1 && g_last_irq == GicVirtualTimer);
}

bool enable_el1_mmu_4k() noexcept {
    // 1 GiB block descriptors (L1, TG0=4KiB, T0SZ=25 -> 39-bit VA)
    // Attr0 = Device-nGnRnE (0x00)
    // Attr1 = Normal WB RW-Alloc (0xFF)
    // Attr2 = Normal Non-Cacheable (0x44) for HDMI framebuffer scanout
    constexpr uint64_t kBlockValid = 0x1ULL;
    constexpr uint64_t kAf = 1ULL << 10;
    constexpr uint64_t kShInner = 3ULL << 8;
    constexpr uint64_t kAttrDev = 0ULL << 2;
    constexpr uint64_t kAttrWb = 1ULL << 2;
    constexpr uint64_t kAttrNc = 2ULL << 2;

    for (uint32_t i = 0; i < 512; ++i) g_l1_pt[i] = 0;

    // 0x0000_0000 .. 0x3FFF_FFFF: MMIO (UART0, GICv3, timers, etc.)
    g_l1_pt[0] = 0x00000000ULL | kBlockValid | kAf | kAttrDev;
    // 0x4000_0000 .. 0xBFFF_FFFF: DRAM (Normal WB)
    g_l1_pt[1] = 0x40000000ULL | kBlockValid | kAf | kShInner | kAttrWb;
    g_l1_pt[2] = 0x80000000ULL | kBlockValid | kAf | kShInner | kAttrWb;
    // 0xC000_0000 .. 0xFFFF_FFFF: High DRAM + FB @ 0xff7f7000 (Normal NC)
    g_l1_pt[3] = 0xC0000000ULL | kBlockValid | kAf | kShInner | kAttrNc;

    asm volatile("dsb sy" ::: "memory");

    constexpr uint64_t kMair = 0x000000000044FF00ULL;
    // T0SZ=25 (39b), IRGN0=1 (WB), ORGN0=1 (WB), SH0=3 (IS), TG0=0 (4K), EPD1=1, IPS=2 (40b PA)
    constexpr uint64_t kTcr = 25ULL | (1ULL << 8) | (1ULL << 10) | (3ULL << 12) | (1ULL << 23) | (2ULL << 32);
    const uint64_t ttbr0 = reinterpret_cast<uint64_t>(g_l1_pt);

    asm volatile("msr mair_el1, %0\n"
                 "msr tcr_el1, %1\n"
                 "msr ttbr0_el1, %2\n"
                 "isb\n"
                 "tlbi vmalle1\n"
                 "dsb sy\n"
                 "isb"
                 :: "r"(kMair), "r"(kTcr), "r"(ttbr0) : "memory");

    uint64_t sctlr = 0;
    asm volatile("mrs %0, sctlr_el1" : "=r"(sctlr));
    sctlr |= (1ULL << 0) | (1ULL << 2) | (1ULL << 12); // M | C | I
    asm volatile("msr sctlr_el1, %0\nisb" :: "r"(sctlr) : "memory");

    uint64_t check = 0;
    asm volatile("mrs %0, sctlr_el1" : "=r"(check));
    return (check & 1ULL) != 0;
}

} // namespace

extern "C" void probe_irq_handler(void) noexcept {
    uint32_t irq = gicv3_ack();
    if (irq < 1020u) {
        g_last_irq = irq;
        if (irq == GicVirtualTimer) {
            uint64_t zero = 0;
            asm volatile("msr cntv_ctl_el0, %0\nisb" :: "r"(zero));
            g_timer_irqs = g_timer_irqs + 1;
        }
        gicv3_eoi(irq);
    }
}

extern "C" void probe_sync_handler(uint64_t esr, uint64_t elr, uint64_t far) noexcept {
    using namespace pectin::uartlog;
    early_puts("\n[TRAP] EL1 Sync Exception!\n");
    put_kv("ESR_EL1: ", esr);
    put_kv("ELR_EL1: ", elr);
    put_kv("FAR_EL1: ", far);
}

extern "C" void secondary_main(uint32_t cpu) noexcept {
    using namespace pectin::sun60iw2;
    uint64_t midr = 0;
    asm volatile("mrs %0, midr_el1" : "=r"(midr));
    auto *gicr = reinterpret_cast<GicRegisterBank>(kGicrBase + cpu * kGicrStride);
    gicv3_cpu_init(gicr);
    g_cpu_midr[cpu] = static_cast<uint32_t>(midr);
    asm volatile("dmb sy" ::: "memory");
    g_cpu_online[cpu] = 1;
    asm volatile("dmb sy\nsev" ::: "memory");
}

extern "C" void probe_main(uint64_t) noexcept {
    using namespace pectin::sun60iw2;
    using namespace pectin::uartlog;

    early_puts("\n=== Pectin-A733 sun60iw2 SMP + GICv3 IRQ + MMU + FB Probe ===\n");

    uint64_t cur_el = 0, mpidr = 0, cntfrq = 0, mmfr0 = 0, midr0 = 0;
    asm volatile("mrs %0, CurrentEL" : "=r"(cur_el));
    asm volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    asm volatile("mrs %0, cntfrq_el0" : "=r"(cntfrq));
    asm volatile("mrs %0, id_aa64mmfr0_el1" : "=r"(mmfr0));
    asm volatile("mrs %0, midr_el1" : "=r"(midr0));

    put_kv("CurrentEL      : ", (cur_el >> 2) & 3u);
    put_kv("MPIDR_EL1      : ", mpidr);
    put_kv("CNTFRQ_EL0     : ", cntfrq);
    put_kv("ID_AA64MMFR0   : ", mmfr0);
    early_puts("  Granules: 4K=");
    early_puts(((mmfr0 >> 28) & 0xfu) == 0 ? "yes" : "no");
    early_puts(" 16K=");
    early_puts(((mmfr0 >> 20) & 0xfu) == 1 ? "yes" : "no");
    early_puts(" 64K=");
    early_puts(((mmfr0 >> 24) & 0xfu) == 0 ? "yes\n" : "no\n");

    auto *gicd = reinterpret_cast<GicRegisterBank>(kGicdBase);
    auto *gicr0 = reinterpret_cast<GicRegisterBank>(kGicrBase);
    gicv3_shared_init(gicd, 256);
    gicv3_cpu_init(gicr0);
    g_cpu_midr[0] = static_cast<uint32_t>(midr0);
    g_cpu_online[0] = 1;

    uint32_t online_mask = 1u;
    const uint64_t entry_pa = reinterpret_cast<uint64_t>(&secondary_entry);
    for (uint32_t cpu = 1; cpu < kCpuCount; ++cpu) {
        const int64_t rc = psci_cpu_on(static_cast<uint64_t>(cpu) << 8, entry_pa, cpu);
        if (rc == 0) {
            uint64_t start = 0, now = 0;
            asm volatile("mrs %0, cntvct_el0" : "=r"(start));
            while (!g_cpu_online[cpu]) {
                asm volatile("mrs %0, cntvct_el0" : "=r"(now));
                if (now - start > cntfrq / 10u) break;
                asm volatile("yield" ::: "memory");
            }
        }
        early_puts("CPU");
        early_putc(static_cast<char>('0' + cpu));
        if (g_cpu_online[cpu]) {
            online_mask |= (1u << cpu);
            early_puts(" online MIDR=");
            put_hex32(g_cpu_midr[cpu]);
            early_puts(cpu >= kBigCpuStart ? " (A76)\n" : " (A55)\n");
        } else {
            early_puts(" FAILED rc=");
            put_hex64(static_cast<uint64_t>(rc));
            early_putc('\n');
        }
    }

    const bool irq_ok = test_timer_irq(cntfrq);
    early_puts(irq_ok ? "[PASS] GICv3 PPI 27 virtual timer IRQ delivered.\n"
                      : "[FAIL] GICv3 PPI 27 timer IRQ timed out.\n");

    const bool mmu_ok = enable_el1_mmu_4k();
    uint64_t sctlr_now = 0;
    asm volatile("mrs %0, sctlr_el1" : "=r"(sctlr_now));
    put_kv(mmu_ok ? "[PASS] EL1 MMU enabled, SCTLR_EL1=" : "[FAIL] EL1 MMU disabled, SCTLR_EL1=", sctlr_now);

    paint_fb_status(online_mask, irq_ok, mmu_ok);
    early_puts("Framebuffer 0xff7f7000 painted (8 CPU + IRQ + MMU blocks).\n");
    early_puts("[PASS] sun60iw2 SMP + GICv3 IRQ + MMU + FB probe complete.\n");
}
