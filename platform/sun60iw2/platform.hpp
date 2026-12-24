#pragma once
#include <stdint.h>
#include "sun60iw2_hw.hpp"

namespace pectin::platform {

inline void dsb_ld() noexcept { asm volatile("dsb ld" ::: "memory"); }
inline void dsb_st() noexcept { asm volatile("dsb st" ::: "memory"); }
inline void dsb_sy() noexcept { asm volatile("dsb sy" ::: "memory"); }

// A733 encodes cluster/core in MPIDR_EL1 Aff1 (0..5 = Cortex-A55, 6..7 = Cortex-A76).
inline uint32_t current_cpu_index() noexcept {
    uint64_t mpidr;
    asm volatile("mrs %0, mpidr_el1" : "=r"(mpidr));
    return static_cast<uint32_t>((mpidr >> 8) & 0xffu);
}

inline bool is_a76_core(uint32_t cpu_idx) noexcept {
    return cpu_idx >= sun60iw2::kBigCpuStart && cpu_idx < sun60iw2::kCpuCount;
}

} // namespace pectin::platform
