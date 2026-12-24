#include <stdint.h>
#include "../sun60iw2_hw.hpp"
#include "../uart_log.hpp"
#include "../platform.hpp"
#include "../../../kernel/translation/gicv3.h"

extern "C" void secondary_entry(void);

namespace {

constexpr uint64_t kFbBase = 0xff7f7000ULL;
constexpr uint32_t kFbWidth = 1920u;
constexpr uint32_t kFbHeight = 1080u;
constexpr uint64_t kPsciCpuOn = 0xc4000003ULL;

volatile uint32_t g_cpu_online[pectin::sun60iw2::kCpuCount]{};
volatile uint32_t g_cpu_midr[pectin::sun60iw2::kCpuCount]{};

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

void paint_fb_test(uint32_t online_mask) noexcept {
    auto *fb = reinterpret_cast<volatile uint32_t *>(kFbBase);
    // Deep slate background + 8 CPU status blocks (green = online, red = offline)
    for (uint32_t y = 0; y < 120; ++y) {
        volatile uint32_t *row = fb + y * kFbWidth;
        for (uint32_t x = 0; x < kFbWidth; ++x) {
            uint32_t color = 0x00182430u;
            if (y >= 24 && y < 96 && x >= 40 && x < 40 + 8 * 120) {
                uint32_t idx = (x - 40) / 120;
                uint32_t off = (x - 40) % 120;
                if (off < 96) {
                    bool up = (online_mask & (1u << idx)) != 0;
                    color = up ? (idx >= 6 ? 0x002ecc71u : 0x0027ae60u) : 0x00c0392bu;
                }
            }
            row[x] = color;
        }
    }
    asm volatile("dsb sy" ::: "memory");
}

} // namespace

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

    early_puts("\n=== Pectin-A733 sun60iw2 SMP + Framebuffer Probe ===\n");

    uint64_t cur_el = 0, mpidr = 0, cntfrq = 0, midr0 = 0;
    asm volatile("mrs %0, CurrentEL" : "=r"(cur_el));
    asm volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    asm volatile("mrs %0, cntfrq_el0" : "=r"(cntfrq));
    asm volatile("mrs %0, midr_el1" : "=r"(midr0));

    put_kv("CurrentEL : ", (cur_el >> 2) & 3u);
    put_kv("MPIDR_EL1 : ", mpidr);
    put_kv("CNTFRQ_EL0: ", cntfrq);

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

    paint_fb_test(online_mask);
    early_puts("Framebuffer 0xff7f7000 painted (8 CPU status blocks).\n");
    early_puts("[PASS] sun60iw2 SMP + GICv3 + FB probe complete.\n");
}
