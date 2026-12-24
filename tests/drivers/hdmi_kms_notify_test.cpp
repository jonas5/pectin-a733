// SPDX-License-Identifier: MIT
// Run each case in a fresh process to reset cached mappings.
#include <cstdlib>
#include <cstdio>
#include <map>
#include <set>
#include "vma2_kpi.hpp"
#include "hdmi_kms_bcm2712.hpp"
#include "paired_start.hpp"
#include "output_signal.hpp"
#include "board_planes.hpp"
#include "hvs_plane.hpp"
#include "board_clock.hpp"
#include "bcm2712_resources.hpp"
#include "core_positions.hpp"

using namespace pectin;
namespace banks = pectin::bcm2712_resources;
namespace {
IOLock engine;
unsigned chip, port;
uint32_t clock_ceiling = 700'000'000;
bool enabled = true;
uint64_t deny;
bool empty_success;
std::set<uint64_t> mapped;
std::map<uint64_t, uint32_t> registers;

using Checks = hdmi_kms::ModeWaits;
constexpr auto avi = hdmi_kms::calc::AviLocation::mask;

// Each check can remain unmatched or match on its first or final sample.
// FIFO bit zero represents the initial read, followed by up to eleven polls.
struct WaitModel {
    unsigned expected_slot = 0x600;
    bool hdmi = true;
    unsigned faults = 0, last = 0, fifo = 0xfff;
    unsigned valve_writes = 0, scheduler_writes = 0, fifo_reads = 0;
    unsigned packet_words = 0, enables = 0, arms = 0;
    unsigned stop = 0, scheduler = 0, idle = 0, active = 0;

    bool matches(Checks::Check which, unsigned &count, unsigned budget) {
        ++count;
        assert(count <= budget);
        return !(faults & which) && (!(last & which) || count == budget);
    }

    uint32_t read(uint64_t base, uint32_t off, uint32_t word) {
        const auto &h = port ? banks::hdmi1 : banks::hdmi0;
        const auto &valve = port ? banks::pixelvalve1 : banks::pixelvalve0;
        if (base == valve.base && off == 4 && valve_writes == 1) {
            return matches(Checks::valve_stop, stop, 6) ? word & ~1u : word | 1u;
        }
        if (base != h.hdmi.base) return word;
        if (off == 0xe8 && scheduler_writes == 2) {
            const auto mask = pectin::scheduler::mode_active;
            return matches(Checks::scheduler, scheduler, 201) == hdmi ? word | mask : word & ~mask;
        }
        if (off == 0xcc) {
            if (enables) return matches(Checks::avi_active, active, 51) ? avi : 0;
            return matches(Checks::avi_idle, idle, 51) ? 0 : avi;
        }
        if (off == 0x7c) {
            assert(fifo_reads < 12);
            const auto mask = pectin::fifo::recenter_done;
            return ((fifo >> fifo_reads++) & 1u) ? word | mask : word & ~mask;
        }
        return word;
    }

    void write(uint64_t base, uint32_t off, uint32_t value) {
        const auto &h = port ? banks::hdmi1 : banks::hdmi0;
        const auto &valve = port ? banks::pixelvalve1 : banks::pixelvalve0;
        if (base == valve.base && off == 4) ++valve_writes;
        if (base == h.hdmi.base && off == 0xe8) ++scheduler_writes;
        if (base == h.hdmi.base && off == 0xc4 && (value & avi)) ++enables;
        if (base == h.packet.base) {
            assert(idle && !(faults & Checks::avi_idle) && !enables);
            ++packet_words;
        }
        if (base == banks::hvs.base && off == scanout_image::channel(chip == 0x54, port).head) {
            assert(value == expected_slot);
            ++arms;
        }
    }
};

struct Trace {
    bool accept{}, notify{};
    unsigned reset_writes{};
    uint32_t reset_values[2]{};
    unsigned locks{}, unlocks{}, denials{}, callbacks{}, accesses{}, writes{}, clocks{}, scdc{};
    uint32_t rates[3]{};
    unsigned enabled_clocks{};
    uint8_t sink_config{};
    WaitModel waits{};
} trace;

void before_program() noexcept {
    assert(engine.held && trace.accept && trace.notify);
    assert(mapped.size() == 10 && trace.accesses == 0 && trace.callbacks == 0);
    ++trace.callbacks;
}

// Only the chip ID read belongs to validation. Even the initial PixelValve
// read of the shutdown sequence must follow the callback.
void programming() {
    assert(engine.held && trace.accept && trace.callbacks == unsigned(trace.notify));
    ++trace.accesses;
}
}

IOLock *kpi_IOLockAlloc() { return &engine; }
void kpi_IOLockFree(IOLock *) { assert(false); }
void kpi_IOLockLock(IOLock *lock) {
    assert(lock == &engine && !engine.held);
    engine.held = true;
    ++trace.locks;
}
void kpi_IOLockUnlock(IOLock *lock) {
    assert(lock == &engine && engine.held);
    engine.held = false;
    ++trace.unlocks;
}
int kpi_PE_parse_boot_argn(const char *key, void *out, int length) {
    assert(engine.held && !trace.callbacks && std::strcmp(key, "pi5_kms") == 0);
    assert(length == sizeof(uint32_t));
    *static_cast<uint32_t *>(out) = enabled;
    return 1;
}

bool MmioRegion::map(uint64_t address, size_t length) noexcept {
    assert(engine.held && !trace.callbacks && !trace.accesses);
    if (address == deny) {
        ++trace.denials;
        return empty_success;
    }
    mapped.insert(address);
    base = address;
    bytes = length;
    return true;
}
uint32_t MmioRegion::rd32(uint32_t off) const noexcept {
    assert(valid() && off % 4 == 0 && off + 4ull <= bytes);
    if (base == banks::hvs.base && off == 0) {
        assert(engine.held && !trace.callbacks);
        return chip;
    }
    programming();
    return trace.waits.read(base, off, registers[base + off]);
}
void MmioRegion::wr32(uint32_t off, uint32_t value) const noexcept {
    assert(valid() && off % 4 == 0 && off + 4ull <= bytes);
    programming();
    ++trace.writes;
    trace.waits.write(base, off, value);
    if (base == banks::dvp_controller.base && off == 4) {
        assert(trace.reset_writes < 2);
        trace.reset_values[trace.reset_writes++] = value;
    }
    registers[base + off] = value;
}

void kpi_IOSleep(unsigned) { programming(); }
void pectin::udelay(uint32_t) noexcept { programming(); }
bool mbox::get_max_clock_rate(uint32_t, uint32_t *hz) noexcept {
    // Both read-only maximum queries precede the callback and shutdown.
    assert(engine.held && !trace.callbacks && !trace.accesses);
    *hz = clock_ceiling;
    return true;
}
static unsigned clock_index(uint32_t id) {
    assert(id == mbox::kClkM2mc || id == mbox::kClkPixelBvb || id == mbox::kClkDisp);
    return id == mbox::kClkM2mc ? 0u : id == mbox::kClkPixelBvb ? 1u : 2u;
}
bool mbox::set_clock_state(uint32_t id, uint32_t state) noexcept {
    programming();
    assert(state == 1);
    trace.enabled_clocks |= 1u << clock_index(id);
    return true;
}
bool mbox::get_clock_rate(uint32_t, uint32_t *) noexcept {
    assert(false); // No untracked peer in this model.
    return false;
}
bool mbox::set_clock_rate(uint32_t id, uint32_t hz, uint32_t, uint32_t *actual) noexcept {
    programming();
    if (actual) *actual = hz;
    trace.rates[clock_index(id)] = hz;
    ++trace.clocks;
    return true;
}
bool mbox::scdc_write(uint32_t output, uint8_t offset, uint8_t value) noexcept {
    programming();
    assert(output == port);
    assert(offset == 0x20);
    trace.sink_config = value;
    ++trace.scdc;
    return true;
}

#ifdef PECTIN_KMS_FORCE_REJECTION
// Force one late validation failure at a time without bypassing the calculator.
namespace pectin::hdmi_kms::calc {
enum class Failure { avi, plan, profile };
static Failure failure;
static bool injected;
}
namespace pectin::transmit_values {
static Plan test_plan(uint32_t hz) noexcept {
    using namespace hdmi_kms::calc;
    if (failure == Failure::profile) {
        injected = true;
        auto invalid = make_plan(hz);
        invalid.profile = 3;
        return invalid;
    }
    assert(failure == Failure::plan);
    injected = true;
    return {};
}
}
namespace pectin::board_signal {
static bool test_avi(uint16_t width, uint16_t height, uint8_t vic, avi_image::Image &frame) noexcept {
    using namespace hdmi_kms::calc;
    if (failure != Failure::avi) return metadata(width, height, vic, frame);
    injected = true;
    return false;
}
}
#define metadata test_avi
#define make_plan test_plan
#include "hdmi_kms_bcm2712.cpp"
#undef make_plan
#undef metadata
#endif

namespace {
constexpr mbox::EdidTiming mode{
    .width = 1920, .height = 1080, .refresh_mhz = 60000,
    .h_blank = 280, .h_fp = 88, .h_sw = 44, .v_blank = 45, .v_fp = 4, .v_sw = 5,
    .pclk_hz = 148'500'000, .flags = mbox::kEdidFlagHPos | mbox::kEdidFlagVPos,
    .vic = 16, .preferred = false,
};
void request(bool accept, mbox::EdidTiming t = mode, bool notify = true,
             uint64_t pa = 0x100000000ull, unsigned stride = 7680, unsigned slot = 0x600) {
    trace = {.accept = accept, .notify = notify};
    trace.waits.expected_slot = slot;
    const uint32_t initial = notify ? 0xaaaaaaaau : 0x55555555u;
    registers[banks::dvp_controller.base + 4] = initial;
    hdmi_kms::ModeSetResult out;
    std::memset(&out, 0xff, sizeof out);
    const bool ok = hdmi_kms::set_mode(port, t, pa, stride, slot, true, true, out,
                                       notify ? before_program : nullptr);
    assert(ok == accept && !engine.held && trace.locks == 1 && trace.unlocks == 1);
    assert(trace.callbacks == unsigned(accept && notify));
    if (ok) {
        assert(out.ok && out.pclk_hz == t.pclk_hz && out.hvs_d0 == (chip == 0x54));
        assert(trace.writes && trace.clocks);
        if (t.pclk_hz == 148'500'000) {
            const auto& device = port ? banks::hdmi1 : banks::hdmi0;
            assert(registers.at(device.phy.base + 0x2c) == 0x407);
            assert(registers.at(device.rm.base + 0x18) == 0x98100000);
        }
        const auto selector = (port ? banks::hdmi1 : banks::hdmi0).reset_selector;
        const uint32_t mask = 1u << selector;
        assert(trace.reset_writes == 2);
        assert(trace.reset_values[0] == (initial | mask));
        assert(trace.reset_values[1] == (initial & ~mask));
        assert(out.waits.checked == 31u);
        assert(out.waits.expired == 0);
        assert(out.pclk_hz == t.pclk_hz);
        assert(trace.waits.scheduler == 1 && trace.waits.fifo_reads == 2);
        if (t.pclk_hz > 340'000'000u) assert(trace.scdc == 2 && trace.sink_config == 3);
    } else {
        const unsigned char zero[sizeof out]{};
        assert(std::memcmp(&out, zero, sizeof out) == 0 && !trace.accesses);
    }
}

#ifndef PECTIN_KMS_FORCE_REJECTION
void check_waits(bool hdmi, unsigned faults, unsigned last, unsigned fifo,
                 uint32_t hz = mode.pclk_hz) {
    auto t = mode;
    t.pclk_hz = hz;
    trace = {.accept = true, .notify = true,
             .waits = {.hdmi = hdmi, .faults = faults, .last = last, .fifo = fifo}};
    hdmi_kms::ModeSetResult out;
    std::memset(&out, 0xff, sizeof out);
    constexpr uint64_t address = 0x123450000ull;
    const bool started = hdmi_kms::set_mode(port, t, address, 7680, 0x600, hdmi, hdmi, out, before_program);
    assert(started && trace.callbacks == 1 && !engine.held && trace.locks == 1 && trace.unlocks == 1);
    const auto &w = trace.waits;
    unsigned checked = 0, expired = 0;
    const auto poll = [&](Checks::Check bit, unsigned count, unsigned limit) {
        if (expired) {
            assert(count == 0);
            return;
        }
        checked |= bit;
        expired = faults & bit;
        assert(count == (expired || (last & bit) ? limit : 1));
    };
    poll(Checks::valve_stop, w.stop, 6);
    assert(w.arms == unsigned(!expired));
    if (expired) {
        assert(!trace.clocks && !trace.reset_writes);
    } else {
        const auto channel = scanout_image::channel(chip == 0x54, port);
        assert(registers[banks::hvs.base + channel.control0] & (1u << 31));
        assert(((uint64_t(out.hvs_primary[5] & 0xffu) << 32) | out.hvs_primary[6]) == address);
    }

    poll(Checks::scheduler, w.scheduler, 201);
    if (hdmi) {
        poll(Checks::avi_idle, w.idle, 51);
        assert(w.packet_words == (expired ? 0u : 9u));
        assert(w.enables == unsigned(!expired));
        poll(Checks::avi_active, w.active, 51);
    } else {
        assert(!w.idle && !w.active && !w.packet_words && !w.enables);
    }
    if (expired) {
        assert(!w.fifo_reads);
    } else {
        checked |= Checks::alignment;
        unsigned polls = 1;
        while (polls <= 11 && !(fifo & (1u << polls))) ++polls;
        if (polls > 11) expired = Checks::alignment;
        assert(w.fifo_reads == 1 + (expired ? 11 : polls));
    }
    assert(out.waits.checked == checked && out.waits.expired == expired);
    assert(out.ok == !expired);

}

void wait_matrix() {
    // Model every combination of misses. Only the prefix through the first
    // failed check may run. Both the first and last allowed matches count.
    for (bool hdmi : {false, true}) {
        for (unsigned faults = 0; faults < 32; ++faults) {
            for (unsigned last : {0u, 31u}) {
                const unsigned fifo = (faults & Checks::alignment) ? 0 : (last ? 1u << 11 : 2u);
                check_waits(hdmi, faults, last, fifo);
            }
        }
        // All initial levels and eleven-poll histories, including continuous
        // high, continuous low and every possible first matching sample.
        for (unsigned history = 0; history < 4096; ++history) {
            check_waits(hdmi, 0, 0, history);
        }
    }

    // Synthetic clocks around the accepted bounds and profile thresholds.
    // Vary three preceding poll delays independently for each missed FIFO.
    constexpr uint32_t rates[] = {
        25'000'000, 25'000'001, 25'175'000, 74'250'000,
        148'499'999, 148'500'000, 148'500'001, 221'999'999, 222'000'000, 222'000'001,
        234'590'000, 241'500'000, 296'999'999, 297'000'000, 297'000'001, 319'750'000,
        339'999'999, 340'000'000, 340'000'001, 594'000'000, 599'999'999, 600'000'000
    };
    unsigned low = 0;
    for (uint32_t hz : rates) {
        for (unsigned last = 0; last < 8; ++last) {
            check_waits(true, 0, last, 0, hz);
            ++low;
        }
    }
    std::printf("PASS chip=%u port=%u 128 wait combinations, 8192 FIFO histories, "
                "%u all-low FIFO starts unconfirmed\n", chip, port, low);
}
#endif
}

// Both scanouts must stop before a shared clock change. No later operation
// may run if a stop, clock request or restart fails.
static void check_paired_start() {
    using paired_start::Result;
    enum Step { stop_secondary, stop_primary, clocks, start_primary, start_secondary, complete };
    for (unsigned fail = 0; fail <= complete; ++fail) {
        unsigned next = 0;
        auto step = [&](Step current) {
            assert(next == unsigned(current));
            return next++ != fail;
        };
        auto run = [&](bool ready) {
            return paired_start::run(ready,
                [&](unsigned i) { return step(i ? stop_secondary : stop_primary); },
                [&] { return step(clocks); },
                [&](unsigned i) { return step(i ? start_secondary : start_primary); });
        };
        assert(run(false) == Result::rejected && next == 0);
        assert(run(true) == (fail == complete ? Result::complete : Result::uncertain));
        assert(next == (fail == complete ? unsigned(complete) : fail + 1));
    }
}

int main(int argc, char **argv) {
    check_paired_start();
    assert(argc == 4);
    chip = std::atoi(argv[1]);
    port = std::atoi(argv[2]);
    assert(port < 2);
#ifdef PECTIN_KMS_FORCE_REJECTION
    using namespace hdmi_kms::calc;
    for (auto fault : {Failure::avi, Failure::plan, Failure::profile}) {
        failure = fault;
        injected = false;
        request(false);
        assert(injected);
    }
#else
    const auto &h = port ? banks::hdmi1 : banks::hdmi0;
    const auto &valve = port ? banks::pixelvalve1 : banks::pixelvalve0;
    const banks::Interval regions[] = {banks::hvs, banks::hd, banks::dvp_controller,
        h.hdmi, h.dvp, h.phy, h.rm, h.packet, h.csc, valve};
    const int bank = std::atoi(argv[3]);
    if (bank >= 0) {
        assert(bank < 10);
        deny = regions[bank].base;
        request(false);
        assert(trace.denials == 1);
        empty_success = true;
        request(false); // Mapper claimed success but published no usable view.
        assert(trace.denials == 1);
        empty_success = false;
        deny = 0;
        request(true); // retry partial mappings
        return 0;
    }
    if (chip != 0x53 && chip != 0x54) {
        request(false);
        return 0;
    }
    enabled = false;
    request(false);
    enabled = true;
    const auto selected = port;
    port = 2;
    request(false);
    port = selected;
    for (auto field : {&mbox::EdidTiming::width, &mbox::EdidTiming::height,
                       &mbox::EdidTiming::h_blank, &mbox::EdidTiming::v_blank,
                       &mbox::EdidTiming::h_sw, &mbox::EdidTiming::v_sw}) {
        auto invalid = mode;
        invalid.*field = 0;
        request(false, invalid);
    }
    for (auto hz : {24'999'999u, 600'000'001u}) {
        auto invalid = mode;
        invalid.pclk_hz = hz;
        request(false, invalid);
    }
    for (bool horizontal : {false, true}) {
        auto edge = mode;
        auto &front = horizontal ? edge.h_fp : edge.v_fp;
        auto &blank = horizontal ? edge.h_blank : edge.v_blank;
        const auto sync = horizontal ? edge.h_sw : edge.v_sw;
        blank = front + sync;
        request(false, edge); // no back porch
        ++blank;
        request(true, edge);  // smallest positive back porch
        front = 0;
        request(true, edge);  // zero front porch is supported
        front = UINT16_MAX;
        request(false, edge); // front plus sync overflows 16 bits
    }
    // Never program a different vertical interval by wrapping a count.
    auto beyond = mode;
    beyond.v_sw = 32;
    beyond.v_blank = 33 + beyond.v_fp;
    request(false, beyond);
    beyond = mode;
    beyond.v_blank = 512 + beyond.v_sw + beyond.v_fp;
    request(false, beyond);
    // Reject invalid descriptors before notification or the first programming access.
    constexpr auto top = 1ull << 40;
    constexpr auto end_aligned = top - 7680ull * mode.height;
    request(false, mode, true, top);
    request(false, mode, true, end_aligned + 1);
    request(false, mode, true, UINT64_MAX);
    request(false, mode, true, 0x100000000ull, 1u << 17);
    request(false, mode, true, 0x100000000ull, 7680, 4087);
    request(false, mode, true, 0x100000000ull, 7680, 4095);
    request(true, mode, true, end_aligned, 7680, 4086);
    request(false, mode, true, 0);
    request(false, mode, true, 0x100000000ull, 7679);
    request(true);
    request(true, mode, false);

    // Cover all three clock bands on both silicon revisions.
    struct Example {
        unsigned width, height, hblank, hfront, hsync, vblank, vfront, vsync, pixel_hz;
        uint32_t first, second;
        bool vpositive;
    };
    constexpr Example timings[] = {
        {3840, 2160, 560, 176, 88, 90, 8, 10, 297'000'000, 0x0a000870, 72, true},
        {3840, 2160, 560, 176, 88, 90, 8, 10, 594'000'000, 0x0a000870, 72, true},
        {3840, 2160, 560, 176, 88, 90, 8, 10, 339'999'000, 0x0a000870, 72, true},
        {3840, 2160, 560, 176, 88, 90, 8, 10, 340'000'000, 0x0a000870, 72, true},
        {3840, 2160, 560, 176, 88, 90, 8, 10, 340'001'000, 0x0a000870, 72, true},
        {1920, 1080, 280,  88, 44, 45, 4,  5, 148'500'000, 0x05000438, 36, true},
        {1920, 1080, 720, 528, 44, 45, 4,  5, 221'999'000, 0x05000438, 36, true},
        {1920, 1080, 720, 528, 44, 45, 4,  5, 222'000'000, 0x05000438, 36, true},
        {1920, 1080, 720, 528, 44, 45, 4,  5, 296'999'000, 0x05000438, 36, true},
        {1024, 2160, 160,  48, 32, 62, 3, 10, 157'860'000, 0x0a000870, 49, false},
        {1024, 2160, 160,  48, 32, 62, 3, 10, 315'710'000, 0x0a000870, 49, false},
    };
    for (const auto& ex : timings) {
        auto actual = mode;
        actual.width = ex.width;
        actual.height = ex.height;
        actual.h_blank = ex.hblank;
        actual.h_fp = ex.hfront;
        actual.h_sw = ex.hsync;
        actual.v_blank = ex.vblank;
        actual.v_fp = ex.vfront;
        actual.v_sw = ex.vsync;
        actual.pclk_hz = ex.pixel_hz;
        actual.flags = mbox::kEdidFlagHPos | (ex.vpositive ? mbox::kEdidFlagVPos : 0);
        actual.vic = 0;
        const auto frame = (ex.width + ex.hblank) * (ex.height + ex.vblank);
        actual.refresh_mhz = (uint64_t{ex.pixel_hz} * 1000 + frame / 2) / frame;
        for (auto off : {0xec, 0xf4, 0xf8, 0x100, 0x104})
            registers[h.hdmi.base + off] = UINT32_MAX;
        for (auto off : {8, 12, 16, 20, 0x54})
            registers[h.phy.base + off] = UINT32_MAX;
        request(true, actual, true, 0x100000000ull, ex.width * 4);
        const auto data = ex.pixel_hz < 222'000'000 ? 0x80828700u :
                          ex.pixel_hz < 297'000'000 ? 0xc0870000u : 0x848f8700u;
        const auto clock = ex.pixel_hz < 222'000'000 ? 0x80828700u :
                           ex.pixel_hz < 297'000'000 ? 0xc0870800u : 0x849f8f00u;
        for (auto off : {8, 12, 16})
            assert(registers.at(h.phy.base + off) == data);
        assert(registers.at(h.phy.base + 20) == clock);
        assert(registers.at(h.phy.base + 0x54) == (ex.pixel_hz >= 340'000'000 ? 3u : 0u));
        // A lower rate can still retire the preceding high-rate config.
        assert(trace.sink_config == (ex.pixel_hz > 340'000'000 ? 3 : 0));
        // Check polarity at the register boundary.
        const auto signs = ex.vpositive ? 0xc000u : 0x4000u;
        assert(registers.at(h.hdmi.base + 0xec) == ((ex.hfront << 16) | signs | ex.width));
        for (auto first : {0xf4, 0x100}) {
            assert(registers.at(h.hdmi.base + first) == ex.first);
            assert(registers.at(h.hdmi.base + first + 4) == ex.second);
        }
        assert(registers.at(valve.base + 0x14) == (ex.second << 16 | ex.vsync));
        assert(registers.at(valve.base + 0x18) == (ex.vfront << 16 | ex.height));
    }

    // Carry register state across a 60 → 120 → 60 Hz transition.
    clock_ceiling = 648'000'000;
    constexpr mbox::EdidTiming boot{
        .width = 2560, .height = 1080, .refresh_mhz = 60001,
        .h_blank = 160, .h_fp = 48, .h_sw = 32, .v_blank = 31, .v_fp = 3, .v_sw = 10,
        .pclk_hz = 181'320'000, .flags = mbox::kEdidFlagHasDtd | mbox::kEdidFlagHPos,
        .vic = 0, .preferred = true,
    };
    auto desktop = boot;
    desktop.refresh_mhz = 119951;
    desktop.v_blank = 64;
    desktop.pclk_hz = 373'250'000;
    desktop.preferred = false;
    auto check_link = [&](bool high) {
        assert(registers.at(h.phy.base) == 0x4f);
        assert(registers.at(h.phy.base + 4) == 0x1cf);
        assert(registers.at(h.phy.base + 0x2c) == (high ? 0x403u : 0x405u));
        assert(registers.at(h.rm.base + 0x18) == (high ? 0x99eb8e38u : 0x94fc71c7u));
        assert(registers.at(h.phy.base + 0x54) == (high ? 3u : 0u));
        assert(trace.sink_config == (high ? 3u : 0u));
        assert(trace.clocks == 3 && trace.enabled_clocks == 7);
        const uint32_t expected[]{high ? 376'982'500u : 183'133'200u,
                                  high ? 300'000'000u : 150'000'000u, 648'000'000u};
        for (unsigned i = 0; i < 3; ++i) assert(trace.rates[i] == expected[i]);
    };
    request(true, boot, false, 0x100000000ull, 10240);
    check_link(false);
    request(true, desktop, true, 0x100000000ull, 10240);
    check_link(true);
    request(true, boot, true, 0x100000000ull, 10240);
    check_link(false);
    assert(trace.scdc); // Clear the high-rate configuration on return.
    clock_ceiling = 700'000'000;

    // A caller may reuse its request during the callback. Program the validated snapshot.
    static auto caller = mode;
    const auto mutate = []() noexcept {
        before_program();
        caller.width = 640;
        caller.height = 480;
    };
    hdmi_kms::ModeSetResult snapshot;
    trace = {.accept = true, .notify = true};
    assert(hdmi_kms::set_mode(port, caller, 0x100000000ull, 7680, 0x600, true, true, snapshot, mutate));
    assert(caller.width == 640 && trace.callbacks == 1 && !engine.held);
    scanout_image::Image plane{};
    assert(scanout_image::compose(
        chip == 0x54, port, mode.width, mode.height, 0x100000000ull, 7680, display::hvs::context, plane));
    for (unsigned i = 0; i < 8; ++i) assert(snapshot.hvs_primary[i] == plane.words[i]);

    // DVI skips both AVI waits. Reuse an HDMI result to catch stale bits.
    trace = {.accept = true, .waits = {.hdmi = false}};
    assert(hdmi_kms::set_mode(port, mode, 0x100000000ull, 7680, 0x600, false, false, snapshot, nullptr));
    assert(snapshot.waits.checked == (Checks::valve_stop | Checks::scheduler | Checks::alignment));
    assert(snapshot.ok && snapshot.waits.expired == 0);

    auto high = mode;
    high.pclk_hz = 594'000'000;
    request(true, high);
    assert(trace.scdc);
    wait_matrix();
#endif
}
