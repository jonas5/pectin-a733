#include "aon_gpio.hpp"

namespace pectin::aon_gpio {
namespace {
IOSimpleLock *lock;
}

bool init() noexcept {
    if (!lock) lock = kpi_IOSimpleLockAlloc();
    return lock != nullptr;
}

void modify(const MmioRegion &bank, uint32_t reg, uint32_t mask, uint32_t bits) noexcept {
    if (lock) kpi_IOSimpleLockLock(lock);
    bank.wr32(reg, (bank.rd32(reg) & ~mask) | (bits & mask));
    if (lock) kpi_IOSimpleLockUnlock(lock);
}
} // namespace pectin::aon_gpio
