#pragma once
#include "vma2_kpi.hpp"

// Bank 0 of the always-on GPIO controller (gpio-brcmstb layout) has no
// set or clear registers. The SD card rails and the ACT LED share it, so
// every read-modify-write of the bank goes through one lock.
namespace pectin::aon_gpio {
inline constexpr uint64_t kPhys = 0x107d517c00ULL;
inline constexpr uint32_t kData = 0x04u, kIoDir = 0x08u; // IODIR: 1 = input

bool init() noexcept;
void modify(const MmioRegion &bank, uint32_t reg, uint32_t mask, uint32_t bits) noexcept;
} // namespace pectin::aon_gpio
