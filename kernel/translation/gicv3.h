#pragma once
#include <stdint.h>

// GICv3 Distributor (GICD) + Redistributor (GICR) + ICC system-register helpers
// for Allwinner A733 (sun60iw2: GICD @ 0x03400000, GICR @ 0x03460000, stride 0x20000).
enum {
    GicdCtlr = 0x0000 / 4,
    GicdIgroup = 0x0080 / 4,
    GicdIsenable = 0x0100 / 4,
    GicdIpriority = 0x0400 / 4,
    GicdIrouter = 0x6000 / 4,

    GicrWaker = 0x0014 / 4,
    GicrSgiBase = 0x10000 / 4, // RD_base + 64 KiB = SGI_base
    GicrIgroup0 = GicrSgiBase + 0x0080 / 4,
    GicrIsenable0 = GicrSgiBase + 0x0100 / 4,
    GicrIpriority0 = GicrSgiBase + 0x0400 / 4,

    GicVirtualTimer = 27u,
    GicLastNormal = 1019u,
    GicIdMask = 1023u,
    GicDefaultPriority = 0xa0a0a0a0u
};

typedef volatile uint32_t *GicRegisterBank;

static inline void gicv3_shared_init(GicRegisterBank gicd, uint32_t lines) {
    if (!gicd) return;
    if (lines > GicLastNormal + 1u) lines = GicLastNormal + 1u;
    for (uint32_t line = 32; line < lines; line += 32)
        gicd[GicdIgroup + line / 32] = UINT32_MAX; // Group 1 Non-secure
    for (uint32_t line = 32; line < lines; line += 4)
        gicd[GicdIpriority + line / 4] = GicDefaultPriority;
    // Enable Affinity Routing (ARE_NS) + Group 1 NS
    gicd[GicdCtlr] = (1u << 4) | (1u << 1);
}

static inline void gicv3_cpu_init(GicRegisterBank gicr) {
    if (gicr) {
        gicr[GicrWaker] &= ~(1u << 1); // Clear ProcessorSleep
        while (gicr[GicrWaker] & (1u << 2)) {} // Wait ChildrenAsleep == 0
        gicr[GicrIgroup0] = UINT32_MAX;
        for (unsigned i = 0; i < 8; ++i)
            gicr[GicrIpriority0 + i] = GicDefaultPriority;
        gicr[GicrIsenable0] = (1u << GicVirtualTimer) | 0xffffu;
    }
    uint64_t sre = 1u;
    __asm__ volatile("msr ICC_SRE_EL1, %0\nisb" :: "r"(sre));
    uint64_t pmr = 0xf0u;
    uint64_t bpr = 0u;
    uint64_t grp = 1u;
    __asm__ volatile("msr ICC_PMR_EL1, %0" :: "r"(pmr));
    __asm__ volatile("msr ICC_BPR1_EL1, %0" :: "r"(bpr));
    __asm__ volatile("msr ICC_IGRPEN1_EL1, %0\nisb" :: "r"(grp));
}

static inline uint32_t gicv3_ack(void) {
    uint64_t iar;
    __asm__ volatile("mrs %0, ICC_IAR1_EL1" : "=r"(iar));
    return (uint32_t)(iar & GicIdMask);
}

static inline void gicv3_eoi(uint32_t irq) {
    uint64_t val = irq & GicIdMask;
    __asm__ volatile("msr ICC_EOIR1_EL1, %0\nisb" :: "r"(val));
}
