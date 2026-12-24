#pragma once

namespace pectin::vmm_identity {

// Processes that must drive real hardware although the kernelcache was built
// for a virtual machine. All others keep the value from /defaults.
//
// WindowServer: 26B131 QuartzCore composites virtual displays in RGBA16Float
// and real ones in BGRA8, which is what the HVS scans out.
// bluetoothd: opens the UART transport only on real hardware.
constexpr bool native(const char *process, bool bluetooth) noexcept {
    const auto is = [process](const char *name) {
        unsigned i = 0;
        while (name[i] && process[i] == name[i]) ++i;
        return process[i] == name[i];
    };
    return is("WindowServer") || (bluetooth && is("bluetoothd"));
}

// Called once the onboard Bluetooth controller is registered.
void enable_bluetooth() noexcept;

}  // namespace pectin::vmm_identity
