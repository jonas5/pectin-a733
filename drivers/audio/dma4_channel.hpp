// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

namespace pectin::dma4_channel {

// Byte offsets from a DMA4 channel's register base.
inline constexpr uint32_t cs_offset      = 0x00;
inline constexpr uint32_t cb_offset      = 0x04;
inline constexpr uint32_t debug_offset   = 0x0c;
inline constexpr uint32_t ti_offset      = 0x10;
inline constexpr uint32_t src_offset     = 0x14;
inline constexpr uint32_t srci_offset    = 0x18;
inline constexpr uint32_t dest_offset    = 0x1c;
inline constexpr uint32_t desti_offset   = 0x20;
inline constexpr uint32_t len_offset     = 0x24;
inline constexpr uint32_t next_cb_offset = 0x28;
inline constexpr uint32_t debug2_offset  = 0x2c;

inline constexpr uint32_t active_mask                      = 1u << 0;
inline constexpr uint32_t waiting_for_write_responses_mask = 1u << 7;
inline constexpr uint32_t error_mask                       = 1u << 10;
inline constexpr uint32_t busy_mask                        = 1u << 24;
inline constexpr uint32_t outstanding_transactions_mask    = 1u << 25;

constexpr bool active(uint32_t cs) noexcept {
    return (cs & active_mask) != 0;
}

constexpr bool waiting_for_write_responses(uint32_t cs) noexcept {
    return (cs & waiting_for_write_responses_mask) != 0;
}

constexpr bool error(uint32_t cs) noexcept {
    return (cs & error_mask) != 0;
}

constexpr bool busy(uint32_t cs) noexcept {
    return (cs & busy_mask) != 0;
}

constexpr bool outstanding_transactions(uint32_t cs) noexcept {
    return (cs & outstanding_transactions_mask) != 0;
}

constexpr uint32_t persistent_policy(uint32_t cs) noexcept {
    constexpr uint32_t qos = 0xffu << 16;  // Normal and panic QoS.
    constexpr uint32_t wait_for_writes = 1u << 28;
    constexpr uint32_t disdebug = 1u << 29;
    return cs & (qos | wait_for_writes | disdebug);
}

constexpr uint64_t control_block_address(uint32_t cb) noexcept {
    return static_cast<uint64_t>(cb) << 5;
}

constexpr uint64_t source_address(uint32_t src, uint32_t srci) noexcept {
    return (static_cast<uint64_t>(srci & 0xffu) << 32) | src;
}

} // namespace pectin::dma4_channel
