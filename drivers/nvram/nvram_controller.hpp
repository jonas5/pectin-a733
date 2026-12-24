#pragma once
// NVRAM controller for the Pi. macOS only publishes the IONVRAM resource once
// a controller registers, and Apple's VM drivers such as AppleVPBootPolicy
// wait for it. In Apple's VMs AppleVirtIONVRAM is that controller.

#include <stddef.h>
#include <stdint.h>

namespace pectin::nvram {

// A bank the controller serves: offset and length must lie inside it.
constexpr bool in_bank(uint64_t offset, uint64_t length, uint64_t size) noexcept {
    return length != 0 && offset < size && length <= size - offset;
}

bool register_controller() noexcept;

} // namespace pectin::nvram
