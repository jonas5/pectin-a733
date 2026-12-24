// SPDX-License-Identifier: MIT
#pragma once

#include "static_program.hpp"
#include "hdmi_clock_bcm2712.hpp"

namespace pectin::phy_sequence {

using static_program::Bank;
using static_program::Op;
using static_program::block;
using static_program::payload;
using static_program::pulse;
using static_program::sleep_ms;
using static_program::write;
// The PHY programs these nine consecutive PLL words while the port is disabled.
inline constexpr uint32_t pll[] = {
    0x810c6000, 0x00b8c451, 0x46402e31,
    0x00b8c005, 0x42410261, 0xcc021001,
    0xc8301c80, 0xb0804444, 0xf80f8000,
};

enum Slot : unsigned { data, clock_lane, divider, mode, count, slots };

// Allow one 60 Hz frame between enabling the two PHY controls.
inline constexpr unsigned hold_us = 3;
inline constexpr unsigned settle_ms = 17;
inline constexpr unsigned max_total_us = hold_us + 1000u * settle_ms;

inline constexpr Op disable[] = {
    write(Bank::a, 0x04, 0),
    write(Bank::a, 0x00, 0),
};

inline constexpr Op enable[] = {
    disable[0],
    disable[1],

    write(Bank::a, 0x1c, hdmi_phy::reference),
    block(Bank::a, 0x60, pll),
    write(Bank::a, 0x44, 0),
    write(Bank::a, 0x28, hdmi_phy::post),
    payload(Bank::a, 0x2c, divider),
    payload(Bank::a, 0x54, mode),
    payload(Bank::a, 0x08, data),
    payload(Bank::a, 0x0c, data),
    payload(Bank::a, 0x10, data),
    payload(Bank::a, 0x14, clock_lane),
    payload(Bank::b, 0x18, count),
    write(Bank::a, 0x194, 1),

    pulse(Bank::a, 0x190, 0, ActiveLevel::low, hold_us),
    write(Bank::a, 0x00, 0x4f),
    sleep_ms(settle_ms),
    write(Bank::a, 0x04, 0x1cf),
};

} // namespace pectin::phy_sequence
