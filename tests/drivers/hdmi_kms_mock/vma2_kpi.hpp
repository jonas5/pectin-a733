// SPDX-License-Identifier: MIT
#pragma once
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace pectin {
struct IOLock { bool held{}; };

struct MmioRegion {
    uint64_t base{};
    size_t bytes{};
    bool valid() const noexcept { return bytes != 0; }
    bool map(uint64_t address, size_t length) noexcept;
    uint32_t rd32(uint32_t offset) const noexcept;
    void wr32(uint32_t offset, uint32_t value) const noexcept;
};

inline void mem_zero(void *p, size_t n) noexcept { std::memset(p, 0, n); }
template<class... Args> void klog(const char *, Args...) noexcept {}
void udelay(uint32_t) noexcept;
}

extern "C" {
pectin::IOLock *kpi_IOLockAlloc();
void kpi_IOLockFree(pectin::IOLock *);
void kpi_IOLockLock(pectin::IOLock *);
void kpi_IOLockUnlock(pectin::IOLock *);
void kpi_IOSleep(unsigned);
int kpi_PE_parse_boot_argn(const char *, void *, int);
}
