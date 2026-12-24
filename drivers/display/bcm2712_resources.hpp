// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::bcm2712_resources {

// CPU physical byte addresses and byte counts in the BCM2712 base trees.
// The HDMI, HVS and pixel valve nodes are disabled in those trees.
struct Interval {
    uint64_t base;
    uint32_t size;
};

struct HdmiResources {
    Interval hdmi;
    Interval dvp;
    Interval phy;
    Interval rm;
    Interval packet;
    Interval csc;
    Interval hd;
    uint32_t audio_clock_selector;
    uint32_t reset_selector;
};

// The DVP clock and reset provider is separate from the per-port DVP regions.
inline constexpr Interval dvp_controller{0x107c700000, 0x10};
inline constexpr uint32_t dvp_input_hz = 108000000;
inline constexpr uint32_t dvp_clock_cells = 1;
inline constexpr uint32_t dvp_reset_cells = 1;

inline constexpr Interval hd{0x107c720000, 0x100};

inline constexpr HdmiResources hdmi0{
    .hdmi = {0x107c701400, 0x300},
    .dvp = {0x107c701000, 0x200},
    .phy = {0x107c701d00, 0x300},
    .rm = {0x107c702000, 0x80},
    .packet = {0x107c703800, 0x200},
    .csc = {0x107c700100, 0x80},
    .hd = hd,
    .audio_clock_selector = 0,
    .reset_selector = 1,
};

inline constexpr HdmiResources hdmi1{
    .hdmi = {0x107c706400, 0x300},
    .dvp = {0x107c706000, 0x200},
    .phy = {0x107c706d00, 0x300},
    .rm = {0x107c707000, 0x80},
    .packet = {0x107c708800, 0x200},
    .csc = {0x107c700180, 0x80},
    .hd = hd,
    .audio_clock_selector = 1,
    .reset_selector = 2,
};

inline constexpr Interval hvs{0x107c580000, 0x1a000};
inline constexpr Interval pixelvalve0{0x107c410000, 0x100};
inline constexpr Interval pixelvalve1{0x107c411000, 0x100};

} // namespace pectin::bcm2712_resources
