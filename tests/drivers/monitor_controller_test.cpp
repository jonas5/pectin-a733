// SPDX-License-Identifier: MIT
#include "monitor_controller.hpp"

#include <algorithm>
#include <cassert>
#include <cstddef>
#include <vector>

namespace {

using namespace pectin::monitor_controller;

struct Access {
    char op;
    uint32_t offset;
    uint32_t value;
    bool operator==(const Access&) const = default;
};

struct Bus {
    std::vector<uint32_t> samples;
    mutable std::size_t polls = 0;
    mutable std::vector<Access> trace;
    uint64_t time = 0;

    void wr32(uint32_t offset, uint32_t value) const {
        trace.push_back({'w', offset, value});
    }

    uint32_t rd32(uint32_t offset) const {
        if (offset == 0x2c) {
            assert(!samples.empty() && polls < 4000);
            const uint32_t status = polls < samples.size() ? samples[polls] : samples.back();
            ++polls;
            trace.push_back({'r', offset, status});
            return status;
        }
        assert(offset >= 0x30 && offset < 0x50 && offset % 4 == 0);
        const uint32_t word = 0x83828180 + (offset - 0x30) * 0x01010101;
        trace.push_back({'r', offset, word});
        return word;
    }

    auto now() { return [this] { return time; }; }
    auto delay() {
        return [this](uint32_t us) {
            assert(us == 20);
            time += us;
        };
    }
};

constexpr uint32_t clock_word = 0x120;

void combined_read() {
    Bus bus;
    bus.samples = {0x41, 0x43, 0x03};
    uint8_t bytes[34] = {};
    uint32_t last = 0;
    assert(read(bus, 224, bytes + 1, clock_word, &last, bus.now(), bus.delay()));
    assert(last == 0x03 && bus.time == 20);
    assert(bytes[0] == 0 && bytes[33] == 0);
    for (unsigned i = 0; i < 32; ++i)
        assert(bytes[i + 1] == 0x80 + i);

    std::vector<Access> expected{
        {'w', 0x2c, 0}, {'w', 0x50, 0x40},
        {'w', 0, 0xa0}, {'w', 4, 224}, {'w', 0x24, 1}, {'w', 0x28, clock_word},
        {'w', 0x2c, 0x41}, {'r', 0x2c, 0x41}, {'r', 0x2c, 0x43}, {'w', 0x2c, 0x40},
        {'w', 0, 0xa1}, {'w', 0x24, 32}, {'w', 0x28, clock_word | 1},
        {'w', 0x2c, 1}, {'r', 0x2c, 3},
    };
    for (uint32_t i = 0; i < 32; i += 4)
        expected.push_back({'r', 0x30 + i, 0x83828180 + i * 0x01010101});
    expected.push_back({'w', 0x2c, 0});
    assert(bus.trace == expected);
}

// Blocks after the second one: a segment first, all in one transfer.
void segment_read() {
    Bus bus;
    bus.samples = {0x43, 0x43, 0x03};
    uint8_t bytes[32] = {};
    assert(read(bus, 256 + 96, bytes, clock_word, nullptr, bus.now(), bus.delay()));
    const std::vector<Access> expected{
        {'w', 0x2c, 0}, {'w', 0x50, 0x40},
        {'w', 0, 0x60}, {'w', 4, 1}, {'w', 0x24, 1}, {'w', 0x28, clock_word},
        {'w', 0x2c, 0x51}, {'r', 0x2c, 0x43}, {'w', 0x2c, 0x50},
        {'w', 0, 0xa0}, {'w', 4, 96}, {'w', 0x24, 1}, {'w', 0x28, clock_word},
        {'w', 0x2c, 0x51}, {'r', 0x2c, 0x43}, {'w', 0x2c, 0x50},
        {'w', 0, 0xa1}, {'w', 0x24, 32}, {'w', 0x28, clock_word | 1},
        {'w', 0x2c, 1}, {'r', 0x2c, 3},
    };
    assert(bus.trace.size() == expected.size() + 9);
    assert(std::equal(expected.begin(), expected.end(), bus.trace.begin()));

    // A display without segments refuses the first byte.
    Bus old;
    old.samples = {0x47};
    uint32_t last = 0;
    assert(!read(old, 256, bytes, clock_word, &last, old.now(), old.delay()));
    assert(last == 0x47 && old.polls == 1);
    assert((old.trace.back() == Access{'w', 0x2c, 0}));
}

void boundaries() {
    uint8_t out[32];
    for (uint32_t offset : {0u, 1u, 96u, 128u}) {
        Bus bus;
        bus.samples = {0x43, 3};
        assert(read(bus, offset, out, clock_word, nullptr, bus.now(), bus.delay()));
    }
    Bus bus;
    uint32_t last = 123;
    for (uint32_t offset : {97u, 127u, 225u, 255u, 353u, 512u, UINT32_MAX})
        assert(!read(bus, offset, out, clock_word, &last, bus.now(), bus.delay()));
    assert(!read(bus, 0, nullptr, clock_word, &last, bus.now(), bus.delay()));
    assert(!read(bus, 0, out, clock_word | 1, &last, bus.now(), bus.delay()));
    assert(!write(bus, 0x20, 3, clock_word | 1, bus.now(), bus.delay()));
    assert(bus.trace.empty() && last == 123 && bus.time == 0);
}

void failures() {
    for (bool second : {false, true}) {
        for (bool timeout : {false, true}) {
            Bus bus;
            if (second)
                bus.samples = {0x41, 0x43};
            const uint32_t status = (second ? 0u : 0x40u) | (timeout ? 5u : 7u);
            bus.samples.push_back(status);
            uint8_t out[32] = {};
            uint32_t last = 0;
            assert(!read(bus, 0, out, clock_word, &last, bus.now(), bus.delay()));
            assert(last == status);
            assert(bus.time == (second ? 20u : 0u) + (timeout ? 30'000u : 0u));
            assert(bus.polls == (second ? 2u : 0u) + (timeout ? 1500u : 1u));
            for (auto byte : out)
                assert(byte == 0);
            for (const auto& access : bus.trace) {
                if (access.op == 'r')
                    assert(access.offset == 0x2c);
                if (!second && access.offset == 0)
                    assert(access.value == 0xa0);
            }
            assert((bus.trace.back() == Access{'w', 0x2c, 0}));
        }
    }
}

// Separate the attempt budget from the elapsed-time limit.
void poll_limits() {
    for (uint32_t elapsed : {0u, 30000u}) {
        Bus bus;
        bus.samples = {1};
        auto advance = [&](uint32_t pause) {
            assert(pause == 20);
            bus.time += elapsed;
        };
        assert(!write(bus, 0x20, 3, clock_word, bus.now(), advance));
        assert(bus.polls == (elapsed ? 1u : 1500u));
        assert((bus.trace.back() == Access{'w', 0x2c, 0}));
    }
}

// Ignore intermediate status words until the controller sets the done bit.
void recorded_statuses() {
    for (uint32_t terminal : {0x43u, 0x03u, 0x47u}) {
        Bus bus;
        bus.samples = {0x51, 1, 0x11, 0x21, 0, terminal};
        assert(write(bus, 0x20, 3, 0x90, bus.now(), bus.delay()) == (terminal != 0x47));
        assert(bus.polls == 6);
        assert((bus.trace.back() == Access{'w', 0x2c, 0}));
    }
}

void scdc_write() {
    for (uint32_t status : {3u, 7u}) {
        Bus bus;
        bus.samples = {status};
        assert(write(bus, 0x20, 3, clock_word, bus.now(), bus.delay()) == (status == 3));
        const std::vector<Access> expected{
            {'w', 0x2c, 0}, {'w', 0x50, 0x40}, {'w', 0, 0xa8}, {'w', 4, 0x320},
            {'w', 0x24, 2}, {'w', 0x28, clock_word}, {'w', 0x2c, 1},
            {'r', 0x2c, status}, {'w', 0x2c, 0},
        };
        assert(bus.trace == expected);
    }
}

} // namespace

int main() {
    combined_read();
    segment_read();
    boundaries();
    failures();
    poll_limits();
    recorded_statuses();
    scdc_write();
}
