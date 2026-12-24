#pragma once
#include "vma2_kpi.hpp"

namespace pectin::power {

// IOPMPowerState of 26B131 (96 bytes, see AppleUSBHostController::_sDefaultPowerStates).
struct State {
    uint64_t version, capabilities, output, input, static_power, order;
    uint64_t power_to_attain, time_to_attain, settle_up, time_to_lower, settle_down, budget;
};
static_assert(sizeof(State) == 0x60u);

// systemWillShutdown specifiers: kIOMessageSystemWillPowerOff and kIOMessageSystemWillRestart.
inline constexpr uint32_t will_power_off = 0xe0000250u, will_restart = 0xe0000310u;

constexpr bool stopping(uint32_t specifier) noexcept {
    return specifier == will_power_off || specifier == will_restart;
}

} // namespace pectin::power

extern "C" {
void kpi_IOService_PMinit(pectin::IOService *);
void kpi_IOService_joinPMtree(pectin::IOService *parent, pectin::IOService *child);
pectin::IOService *kpi_IOService_getPMRootDomain();
pectin::IOReturn kpi_IOService_registerPowerDriver(pectin::IOService *self, pectin::IOService *driver,
                                                   pectin::power::State *states, unsigned long count);
void kpi_IOService_makeUsable(pectin::IOService *);
void kpi_IOService_systemWillShutdown(pectin::IOService *, pectin::IOOptionBits specifier);
}

namespace pectin::power {

// IOPMrootDomain calls systemWillShutdown on every service of the power plane
// before it powers off or restarts, as on a Mac. A service that overrides it
// must call kpi_IOService_systemWillShutdown when done, which acknowledges it.
inline bool join(IOService *service) noexcept {
    static constexpr State states[2] = {
        {1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0},
        {1, 0x8002u, 2, 2, 0, 0, 0, 0, 0, 0, 0, 0},   // kIOPMPowerOn | kIOPMDeviceUsable
    };
    IOService *root = kpi_IOService_getPMRootDomain();
    if (!service || !root) return false;
    kpi_IOService_PMinit(service);
    kpi_IOService_joinPMtree(root, service);
    if (kpi_IOService_registerPowerDriver(service, service, const_cast<State *>(states), 2u) != kIOReturnSuccess)
        return false;
    kpi_IOService_makeUsable(service);
    return true;
}

} // namespace pectin::power
