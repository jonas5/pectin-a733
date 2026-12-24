// SPDX-License-Identifier: MIT
#pragma once
#define PECTIN_HDMI_AUDIO_HOST_TEST 1
#include <cassert>
#include <cstdint>
#include <cstring>

namespace pectin {
struct IOLock { bool held; };
inline IOLock mock_lock{};
inline bool lock_available = true;
inline IOLock *kpi_IOLockAlloc() { return lock_available ? &mock_lock : nullptr; }
inline void kpi_IOLockFree(IOLock *) { assert(false); }
inline void kpi_IOLockLock(IOLock *lock) { assert(!lock->held); lock->held = true; }
inline void kpi_IOLockUnlock(IOLock *lock) { assert(lock->held); lock->held = false; }
inline constexpr uint32_t kHostPageSize = 16384;
struct MmioRegion {
    uint64_t base{};
    size_t bytes{};
    bool valid() const noexcept { return bytes != 0; }
    bool map(uint64_t address, size_t length) noexcept {
        base = address;
        bytes = length;
        return true;
    }
    uint32_t rd32(uint32_t offset) const noexcept;
    void wr32(uint32_t offset, uint32_t value) const noexcept;
};

namespace platform {
alignas(kHostPageSize) inline uint32_t ring[32768];
struct UncachedDmaRegion {
    uint64_t phys{}, uncached_va{};
    bool valid() const noexcept { return phys != 0; }
    bool alloc(size_t length, size_t alignment) noexcept {
        assert(length <= sizeof(ring) && alignment == kHostPageSize);
        phys = 0x200000;
        uncached_va = reinterpret_cast<uintptr_t>(ring);
        return true;
    }
    void release() noexcept { phys = uncached_va = 0; }
};
inline void dsb_sy() noexcept {}
}

inline void mem_copy(void *dst, const void *src, size_t size) { std::memcpy(dst, src, size); }
inline bool kpi_PE_parse_boot_argn(const char *, void *, size_t) { return false; }
void kpi_IOSleep(uint32_t ms);
void kpi_IODelay(uint32_t us);
}
