// SPDX-License-Identifier: MIT
#pragma once

#include <stdint.h>

#include "ddc_wire.hpp"
#include "tmds_link.hpp"

namespace pectin::monitor_controller {
// The controller sets both bits on a rejected transfer.
inline constexpr uint32_t done = 1u << 1;
inline constexpr uint32_t rejected = 1u << 2;
inline constexpr uint32_t control = 0x28, command = 0x2c, format = 0x50;
namespace detail {

constexpr uint32_t address = 0x00;
constexpr uint32_t transmit = 0x04;
constexpr uint32_t length = 0x24;
constexpr uint32_t receive = 0x30;
constexpr uint32_t reply_size = format - receive;

static_assert(reply_size == 32 && reply_size % sizeof(uint32_t) == 0);

struct Request {
    uint32_t segment;
    uint32_t write_address;
    uint32_t payload;
    uint32_t size;
    uint32_t read_address;
    uint8_t* reply;
};

bool transact(const auto& region, Request request, uint32_t clock, uint32_t* last,
              auto& now, auto& delay) noexcept {
    constexpr uint32_t direction = 1; // Shared by the I²C wire address and control register.
    constexpr uint32_t start = 1;
    // Restart alone still lets a STOP out. The display keeps its offset across one, but not
    // the segment, so that needs the bit against stops (4) as well.
    const uint32_t hold = request.segment ? 1 << 6 | 1 << 4 : 1 << 6;
    if (clock & direction)
        return false;

    uint32_t status;
    const auto phase = [&](uint32_t wire_address, uint32_t count, uint32_t after) {
        const auto read_bit = wire_address & direction;
        region.wr32(address, wire_address);
        if (!read_bit)
            region.wr32(transmit, request.payload);
        region.wr32(length, count);
        region.wr32(control, clock | read_bit);
        region.wr32(command, start | after);

        const uint64_t began = now();
        status = 0;
        // Bound both elapsed time and the number of polls if the timer stalls.
        for (unsigned left = 1500; left && now() - began < 30'000; --left) {
            status = region.rd32(command);
            if (status & done)
                return !(status & rejected);
            delay(20);
        }
        return false;
    };

    region.wr32(command, 0);
    region.wr32(format, 0x40);
    // The display goes back to segment zero at every STOP.
    if (request.segment) {
        const uint32_t payload = request.payload;
        request.payload = request.segment;
        const bool selected = phase(ddc_wire::segment_address, 1, hold);
        request.payload = payload;
        region.wr32(command, selected ? hold : 0);
        if (!selected) {
            if (last)
                *last = status;
            return false;
        }
    }
    bool ok = phase(request.write_address, request.size, request.reply ? hold : 0);
    if (ok && request.reply) {
        region.wr32(command, hold);
        ok = phase(request.read_address, reply_size, 0);
        if (ok) {
            for (uint32_t i = 0; i < reply_size; i += 4) {
                const uint32_t word = region.rd32(receive + i);
                for (uint32_t j = 0; j < 4; ++j)
                    request.reply[i + j] = static_cast<uint8_t>(word >> (8 * j));
            }
        }
    }
    region.wr32(command, 0);
    if (last)
        *last = status;
    return ok;
}

} // namespace detail

[[nodiscard]] bool read(const auto& region, uint32_t offset, uint8_t* out, uint32_t clock,
                        uint32_t* last, auto now, auto delay) noexcept {
    const auto plan = ddc_wire::next_read(offset, detail::reply_size);
    if (!out || !plan.valid || plan.count != detail::reply_size)
        return false;
    return detail::transact(region, {plan.segment, plan.write_address, plan.offset, 1, plan.read_address, out},
                            clock, last, now, delay);
}

[[nodiscard]] bool write(const auto& region, uint8_t reg, uint8_t value, uint32_t clock,
                         auto now, auto delay) noexcept {
    constexpr uint32_t destination = tmds_link::scdc_address << 1;
    const uint32_t payload = reg | (uint32_t{value} << 8);
    return detail::transact(region, {0, destination, payload, 2, 0, nullptr},
                            clock, nullptr, now, delay);
}

} // namespace pectin::monitor_controller
