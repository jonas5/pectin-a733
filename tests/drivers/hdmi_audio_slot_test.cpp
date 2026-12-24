// SPDX-License-Identifier: MIT
#include "platform.hpp"
#include "stereo_reader.hpp"
#include <cstdio>
#include <map>
#include <string>

namespace pectin {
std::string log_line[2], dma_timeout[2];
template<class... Args> void capture(unsigned index, const char *format, Args... args) {
    char text[512];
    if constexpr (sizeof...(args)) std::snprintf(text, sizeof(text), format, args...);
    else std::snprintf(text, sizeof(text), "%s", format);
    log_line[index] = text;
    if (log_line[index].find("DMA10 did not start") != std::string::npos) dma_timeout[index] = text;
}
template<class... Args> void klog(const char *format, Args... args) { capture(0, format, args...); }
namespace uartlog {
template<class... Args> void log(const char *format, Args... args) { capture(1, format, args...); }
}
}
#include "hdmi_audio_bcm2712.cpp"

static_assert(pectin::hdmi_audio::kMai.running == 0x3028);
static_assert(pectin::hdmi_audio::kStereoMap == 0x10);
static_assert([] {
    using namespace pectin::hdmi_audio;
    constexpr struct { uint32_t hz, divider; } expected[] = {
        {32000, 0x000d2f00}, {44100, 0x01d4c030}, {48000, 0x0008ca00},
        {88200, 0x00ea6030}, {96000, 0x00046500}, {176400, 0x00753030}, {192000, 0x00046501}
    };
    for (const auto& sample : expected) {
        auto rate = supported_rate(0x7f, sample.hz);
        if (!rate || rate->mai_divider != sample.divider) return false;
    }
    return true;
}());

using namespace pectin;
using namespace pectin::hdmi_audio;
namespace {
constexpr uint64_t expected_dma_base = 0x1000010a00ULL;
static_assert(hdmi_dma::registers.address == expected_dma_base);
enum class Event {
    none, status, config, packet, saved_word, clock, gate, delay, setup, descriptor, activate, confirmation, pause, fault
};
std::map<uint64_t, uint32_t> regs;
struct Trial {
    Event change;
    unsigned occurrence;
    bool reconnect;
    unsigned hits{}, words{}, starts{}, stale{}, sleeps{}, busy{}, polls{};
    bool changed{}, transient{}, fail_dma{};
    unsigned dma_reads{}, pauses{}, resets{}, shutdown_writes{};
    bool stuck{}, after_reset_busy{}, change_clock_on_acquire{};
    unsigned busy_on_dma_error{};
    unsigned drop_word{}, drop_config{}, configs{}, arms{}, other_writes{};
    unsigned change_on_poll{}, corrupt_after{}, clock_on_read{}, packet_reads{};
    bool refuse_active{};
} trial{};

void signal(Event event) {
    if (trial.change != event || ++trial.hits != trial.occurrence) return;
    trial.changed = true;
    invalidate_link();
    if (trial.reconnect) reconnect_sink(g_sink_port, g_boot_edid, g_boot_edid_length);
    assert(!same_stream_link());
}

void prepare_case(unsigned port, unsigned chip, bool armed) {
    const auto &h = port ? banks::hdmi1 : banks::hdmi0;
    regs.clear();
    regs[h.hdmi.base + kHotplug] = 1;
    regs[h.hdmi.base + kScheduler] = pectin::scheduler::mode_active;
    regs[h.hdmi.base + kPacketConfig] = kPacketEnable | 4u | (armed ? kAudioSlotMask : 0u);
    regs[kDvpClock + kDvpGateReg] = kPorts[port].clock_gate;
    regs[h.rm.base + kRmOffset] = 0x98100000;
    regs[h.phy.base + kPhyRef] = 0x2036;
    regs[h.phy.base + kPhyPost] = 9;
    regs[h.phy.base + kPhyVco] = 0x407;
    for (unsigned i = 0; i < 9; ++i) regs[h.packet.base + kAudioSlotOffset + 4*i] = 123 + i;
    g_sink_state = kSinkReady;
    g_boot_edid_length = 128;
    g_sink_port = port;
    g_hvs_version = chip;
    g_sink_rates = 0x7f;
    g_owned = g_ungated = g_dma_stuck = false;
    g_packet_return = {};
    g_enable_only = g_armed = g_quiesced = false;
    trial = {};
    assert(prepare());
}
}

uint32_t MmioRegion::rd32(uint32_t offset) const noexcept {
    assert(offset % 4 == 0 && offset + 4 <= bytes);
    if (trial.changed && this != &g_dma) ++trial.stale;
    uint32_t value = regs[base + offset];
    if (this == &g_dma && trial.transient) {
        ++trial.dma_reads;
        regs[base + offset] = 0; // Simulate a transient status that clears on read.
    }
    if (this == &g_dma && offset == kDmaCs && trial.fail_dma && (value & kDmaActive))
        value = ++trial.dma_reads <= 100 ? kDmaError : kDmaActive;
    if (this == &g_dma && offset == kDmaCs && (regs[base + offset] & kDmaActive))
        signal(Event::confirmation);
    if (this == &g_hdmi && offset == kPacketStatus) {
        if (trial.change_clock_on_acquire && trial.polls == 0) regs[g_rm.base + kRmOffset] ^= 1;
        ++trial.polls;
        value = regs[base + kPacketConfig] & 0xffff;
        if (trial.refuse_active) value &= ~kAudioSlotMask;
        if (trial.change_on_poll == trial.polls) regs[g_packet.base + kAudioSlotOffset + 32] ^= 1;
        if (trial.busy) {
            --trial.busy;
            value |= kAudioSlotMask;
        }
        signal(Event::status);
    }
    if (this == &g_packet) {
        if (++trial.packet_reads == trial.clock_on_read) regs[g_phy.base + kPhyVco] ^= 1;
        signal(Event::saved_word);
    }
    if (this == &g_hdmi && offset == kPacketConfig) signal(Event::config);
    if (this == &g_phy && offset == kPhyVco) signal(Event::clock);
    if (this == &g_clock) signal(Event::gate);
    signal(Event::fault);
    return value;
}

void MmioRegion::wr32(uint32_t offset, uint32_t value) const noexcept {
    assert(offset % 4 == 0 && offset + 4 <= bytes);
    if (trial.changed && this != &g_dma) ++trial.stale;
    assert(mock_lock.held);
    if (this != &g_dma) ++trial.other_writes;
    if (this == &g_hdmi && offset == kPacketConfig) {
        if (++trial.configs == trial.drop_config) return;
        if (value & kAudioSlotMask) ++trial.arms;
    }
    if (this == &g_packet) {
        assert(!(regs[g_hdmi.base + kPacketConfig] & kAudioSlotMask));
        assert(regs[g_hdmi.base + kPacketConfig] & kPacketEnable);
        if (++trial.words == trial.drop_word) return;
        if (trial.words == trial.corrupt_after) regs[base + kAudioSlotOffset] ^= 1;
    }
    regs[base + offset] = value;
    if (this == &g_packet) signal(Event::packet);
    if (this == &g_mai || (this == &g_hdmi && offset != kPacketConfig)) signal(Event::setup);
    if (this != &g_dma) return;
    if (offset == kDmaCb) {
        assert(!trial.changed);
        signal(Event::descriptor);
    } else if (offset == kDmaCs && (value & kDmaActive)) {
        assert(!trial.changed);
        ++trial.starts;
        signal(Event::activate);
    } else if (offset == kDmaCs) {
        assert(value == (trial.shutdown_writes == 0 ? g_dma_config : kDmaProtection));
        ++trial.shutdown_writes;
    } else {
        assert(offset == kDmaDebug && (value & kDmaReset) && trial.shutdown_writes == 2);
        ++trial.resets;
        if (trial.fail_dma) trial.busy = trial.busy_on_dma_error;
        if (!trial.stuck) regs[base + kDmaCb] = 0;
        if (trial.after_reset_busy) regs[base + kDmaCs] |= kDmaOutstanding;
    }
}

void pectin::kpi_IOSleep(uint32_t ms) {
    assert(ms == 1);
    ++trial.sleeps;
    signal(Event::delay);
}
void pectin::kpi_IODelay(uint32_t us) {
    assert(us == 10);
    ++trial.pauses;
    signal(Event::pause);
}

namespace {
// Decode all seven rates independently of the driver encoder.
void check_pcm_ring() {
    struct Rate { uint32_t hz; uint8_t status; };
    constexpr Rate rates[] = {
        {32000, 3}, {44100, 0}, {48000, 2}, {88200, 8}, {96000, 10}, {176400, 12}, {192000, 14}
    };
    static_assert(kRingFrames % 192 == 0 && kChannels == 2);
    using platform::ring;
    for (unsigned port : {0, 1}) for (unsigned chip : {0x53, 0x54}) {
        prepare_case(port, chip, false);
        const auto descriptor = ring + 2 * kRingFrames;
        unsigned char saved[sizeof(DmaControlBlock)];
        std::memcpy(saved, descriptor, sizeof saved);
        for (const auto rate : rates) {
            trial = {};
            assert(start(rate.hz) && trial.starts == 1);
            const uint8_t status[24]{4, 0, 0, rate.status, 2};
            const auto check = [&](unsigned frame, int16_t left, int16_t right) {
                const auto index = frame % 192;
                stereo_reader::Pair pair{};
                assert(stereo_reader::decode(ring[2 * frame], ring[2 * frame + 1], index, pair));
                assert(pair.left == left && pair.right == right);
                const bool expected = (status[index / 8] >> (index % 8)) & 1;
                assert(pair.left_status == expected && pair.right_status == expected);
            };
            for (unsigned frame = 0; frame < kRingFrames; ++frame) check(frame, 0, 0);
            for (unsigned i = 0; i <= 0xffffu; ++i) {
                const unsigned frame = (i + kRingFrames - 1) % kRingFrames;
                const auto left = static_cast<int16_t>(i);
                const auto right = static_cast<int16_t>(i ^ 0xaaaa);
                write_frame(frame, left, right);
                check(frame, left, right);
            }
            assert(std::memcmp(saved, descriptor, sizeof saved) == 0);
            assert(stop() && !g_owned && !g_dma_stuck && trial.resets == 1);
            assert(std::memcmp(saved, descriptor, sizeof saved) == 0);
        }
    }
    std::puts("PASS stereo ring, startup silence, seven status codes and all PCM16 values");
}
}

int main() {
    lock_available = false;
    prepare_case(0, 0x53, true);
    const auto untouched = regs;
    assert(!start(48000) && !stop() && !stop_transport());
    assert(regs == untouched && !mock_lock.held);
    lock_available = true;
    check_pcm_ring();
    unsigned cases = 0;
    for (unsigned port : {0, 1}) for (unsigned chip : {0x53, 0x54})
    for (bool armed : {false, true}) for (auto rate : kPcmRates) {
        const auto init = [&] { prepare_case(port, chip, armed); };
        for (bool reconnect : {false, true}) {
            auto change = [&](bool restoring, Event event, unsigned occurrence, unsigned busy = 0) {
                init();
                if (restoring) assert(start(rate.hz));
                trial = {event, occurrence, reconnect};
                trial.busy = busy;
                if (restoring) assert(stop());
                else assert(!start(rate.hz));
                assert(trial.changed && !trial.stale && !trial.starts);
                assert(!g_owned && !g_dma_stuck && g_buffer.valid());
                assert(!regs[expected_dma_base + kDmaCb]);
                ++cases;
            };
            // Disconnect after each presence or transmitter read. Even an
            // immediate reconnect to the same EDID must invalidate this start.
            for (unsigned word = 1; word <= 7; ++word) {
                change(false, Event::fault, word);
                assert(trial.hits == word && !trial.words && !trial.resets);
            }
            // Inject cancellation after each read and write, including the final confirmation.
            for (bool restoring : {false, true}) {
                for (auto event : {Event::packet, Event::status, Event::config,
                                   Event::saved_word, Event::clock, Event::gate}) {
                    init();
                    if (restoring) assert(start(rate.hz));
                    trial = {event, ~0u, false};
                    assert(restoring ? stop() : start(rate.hz));
                    const unsigned count = trial.hits;
                    assert(count > 0);
                    if (!restoring) {
                        trial = {};
                        assert(stop());
                    }
                    for (unsigned index = 1; index <= count; ++index)
                        change(restoring, event, index);
                }
            }
            if (armed) {
                init();
                trial = {Event::config, ~0u, false};
                trial.busy = 101;
                assert(!start(rate.hz) && trial.arms == 1);
                const unsigned count = trial.hits;
                for (unsigned index = 1; index <= count; ++index)
                    change(false, Event::config, index, 101);
            }
            change(true, Event::delay, 1, 1);
            // The complete MAI and clock-regeneration sequence has 11 writes.
            for (unsigned step = 1; step <= 11; ++step) {
                change(false, Event::setup, step);
                assert(!trial.words && !trial.resets && trial.hits == step);
            }
            for (unsigned missed : {1, 50, 100}) {
                change(false, Event::delay, missed, 101);
                assert(trial.polls == missed && trial.sleeps == missed);
            }
            for (auto event : {Event::descriptor, Event::activate, Event::confirmation, Event::pause})
            for (unsigned failure : {0, 1, 2}) {
                init();
                trial = {event, 1, reconnect};
                trial.fail_dma = event == Event::pause;
                trial.stuck = failure == 1;
                trial.after_reset_busy = failure == 2;
                assert(!start(rate.hz) && trial.changed && !trial.stale);
                assert(trial.starts == unsigned(event != Event::descriptor));
                assert(trial.resets == 1 && trial.shutdown_writes == 2);
                assert(trial.pauses == unsigned(event == Event::pause) + (trial.stuck ? 100u : 0u));
                assert(!g_owned && g_dma_stuck == bool(failure) && g_buffer.valid());
                assert(bool(regs[expected_dma_base + kDmaCb]) == trial.stuck);
                // A failed DMA cleanup blocks retry even if MAI has since become idle.
                // A retained MAI enable also prevents a new start on a healthy channel.
                if (!reconnect) reconnect_sink(port, g_boot_edid, g_boot_edid_length);
                if (failure) regs[g_mai.base + kMaiCtl] = 0;
                trial = {};
                assert(!start(rate.hz) && !trial.starts && !trial.resets && !trial.words);
                if (!failure) {
                    // Simulate the interface returning to idle, with no reset by the old stream.
                    regs[g_mai.base + kMaiCtl] = 0;
                    assert(start(rate.hz) && trial.starts == 1 && stop());
                }
                ++cases;
            }
            // Eight DMA reads, two presence reads and five MAI/packet reads.
            for (unsigned step = 1; step <= 15; ++step) {
                init();
                assert(start(rate.hz));
                trial = {Event::fault, step, reconnect};
                log_transport_state(true);
                assert(trial.changed && !trial.stale && trial.hits == (step < 8 ? 8 : step));
                assert(log_line[0] == log_line[1] && log_line[0].find("DMA10 fault") != std::string::npos);
                assert(stop() && !trial.stale);
                ++cases;
            }
        }
        for (bool active : {false, true}) {
            init();
            assert(start(rate.hz));
            trial = {Event::fault, 16, false};
            log_transport_state(active);
            assert(!trial.changed && trial.hits == (active ? 15u : 8u));
            assert(log_line[0] == log_line[1]);
            assert(log_line[0].find(active ? "fault MAI_CTL=" : "DMA10 fault") != std::string::npos);
            trial = {};
            assert(stop());
            ++cases;
        }
        for (auto offset : {kDmaCb, kDmaCs}) {
            init();
            regs[expected_dma_base + offset] = 1;
            trial.transient = true;
            assert(!start(rate.hz) && !trial.starts && !trial.words && trial.dma_reads == 3);
            assert(log_line[0] == log_line[1]);
            assert(log_line[0].find(offset == kDmaCb ? "CB=0x00000001" : "CS=0x00000001") != std::string::npos);
            ++cases;
        }
        init();
        dma_timeout[0].clear();
        dma_timeout[1].clear();
        trial.fail_dma = true;
        assert(!start(rate.hz) && trial.starts == 1 && !g_owned && !g_dma_stuck);
        assert(trial.dma_reads == 100 && trial.pauses == 100);
        assert(dma_timeout[0] == dma_timeout[1] && dma_timeout[0].find("CS=0x00000400") != std::string::npos);
        assert(log_line[0] == log_line[1]);
        ++cases;
        auto original_packet = [&] {
            for (unsigned i = 0; i < 9; ++i)
                assert(regs[g_packet.base + kAudioSlotOffset + 4*i] == 123 + i);
            assert(bool(regs[g_hdmi.base + kPacketConfig] & kAudioSlotMask) == armed);
        };
        init();
        assert(start(rate.hz) && g_packet_return.pending());
        assert(stop_transport() && !mock_lock.held && !g_packet_return.pending());
        original_packet();
        ++cases;

        // A missing payload store must not be hidden by a successful control write.
        for (unsigned word = 1; word <= 9; ++word) {
            init();
            trial.drop_word = word;
            assert(!start(rate.hz) && !trial.starts && !g_packet_return.pending());
            assert(trial.words == word + 9 && trial.arms == unsigned(armed));
            original_packet();
            ++cases;

            init();
            assert(start(rate.hz));
            trial = {};
            trial.drop_word = word;
            assert(!stop() && g_packet_return.pending() && trial.words == word && !trial.arms);
            assert(!(regs[g_hdmi.base + kPacketConfig] & kAudioSlotMask));
            trial = {};
            assert(stop() && !trial.resets && trial.words == 9 && !g_packet_return.pending());
            original_packet();
            ++cases;

            // Interference before the first return must not even clear the flag.
            init();
            assert(start(rate.hz));
            regs[g_packet.base + kAudioSlotOffset + (word - 1) * 4] ^= 1;
            trial = {};
            assert(!stop_transport() && !trial.other_writes && trial.resets == 1);
            assert(!stop() && !start(rate.hz) && !trial.other_writes);
            invalidate_link();
            reconnect_sink(port, g_boot_edid, g_boot_edid_length);
            assert(stop() && !trial.other_writes && !g_packet_return.pending());
            ++cases;

            // The clock moved during the parked snapshot, without a generation change.
            init();
            trial.clock_on_read = word + 9;
            assert(!start(rate.hz) && !trial.words && !trial.starts && !trial.arms);
            assert(g_packet_return.pending() == armed);
            invalidate_link();
            assert(stop() && !g_packet_return.pending());
            ++cases;
        }
        for (unsigned foreign = 0; foreign < 4; ++foreign) {
            init();
            assert(start(rate.hz));
            if (foreign == 0) regs[g_hdmi.base + kPacketConfig] &= ~kAudioSlotMask;
            if (foreign == 1) regs[g_hdmi.base + kPacketConfig] &= ~kPacketEnable;
            if (foreign == 2) regs[g_rm.base + kRmOffset] ^= 1;
            if (foreign == 3) regs[g_phy.base + kPhyVco] ^= 1;
            trial = {};
            assert(!stop_transport() && !trial.other_writes && g_packet_return.pending());
            assert(!start(rate.hz) && !trial.other_writes && !trial.starts);
            invalidate_link();
            assert(stop() && !trial.other_writes && !g_packet_return.pending());
            ++cases;
        }
        for (unsigned poll : {1, 2}) {
            init();
            trial.change_on_poll = poll;
            assert(!start(rate.hz) && !trial.words && !trial.arms && !trial.starts);
            assert(g_packet_return.pending() == (poll == 2 || armed));
            invalidate_link();
            assert(stop() && !g_packet_return.pending());
            ++cases;
        }
        for (bool during_stop : {false, true}) {
            init();
            if (during_stop) assert(start(rate.hz));
            trial = {};
            trial.corrupt_after = 9; // Earlier verified word changed beneath us.
            assert(!(during_stop ? stop() : start(rate.hz)));
            assert(!trial.arms && !trial.starts && g_packet_return.pending());
            trial = {};
            assert(!start(rate.hz) && !trial.other_writes);
            invalidate_link();
            assert(stop() && !trial.other_writes);
            ++cases;
        }

        init();
        trial.drop_config = 2;
        assert(!start(rate.hz) && !trial.starts && !g_packet_return.pending());
        original_packet();
        ++cases;

        init();
        assert(start(rate.hz));
        trial = {};
        trial.drop_config = 1;
        assert(!stop_transport() && !trial.words && !g_quiesced && g_packet_return.pending());
        assert(!start(rate.hz) && trial.configs == 1 && trial.resets == 1);
        invalidate_link();
        assert(stop() && !g_packet_return.pending());
        ++cases;

        if (armed) {
            init();
            trial.drop_config = 1;
            assert(!start(rate.hz) && !trial.words && !trial.starts);
            original_packet();
            ++cases;

            init();
            assert(start(rate.hz));
            trial = {};
            trial.drop_config = 2;
            assert(!stop() && trial.words == 9 && g_packet_return.pending() && !trial.arms);
            trial = {};
            assert(stop() && !trial.resets && !g_packet_return.pending());
            original_packet();
            ++cases;
        }

        init();
        trial.refuse_active = true;
        assert(!start(rate.hz) && !trial.starts && trial.sleeps == 100);
        original_packet();
        ++cases;

        init();
        assert(start(rate.hz));
        trial = {};
        trial.change_on_poll = 1;
        assert(!stop() && !trial.words && !trial.arms);
        invalidate_link();
        assert(stop() && !trial.words);
        ++cases;

        init();
        trial.busy = 101;
        assert(!start(rate.hz) && !trial.words && !g_owned);
        original_packet();
        ++cases;

        init();
        trial.change_clock_on_acquire = true;
        assert(!start(rate.hz) && !trial.words && !g_owned);
        assert(g_packet_return.pending() == armed);
        regs[g_rm.base + kRmOffset] ^= 1;
        if (armed) {
            regs[g_packet.base + kAudioSlotOffset] ^= 1;
            const auto changed = regs;
            assert(!stop() && !start(rate.hz) && regs == changed);
            regs[g_hdmi.base + kPacketConfig] |= kAudioSlotMask;
            const auto rearmed = regs;
            assert(stop() && !trial.words && regs == rearmed);
        } else {
            assert(stop() && !trial.words);
            original_packet();
        }
        ++cases;

        for (auto reg : {kHotplug, kScheduler}) {
            init();
            assert(start(rate.hz));
            const auto saved = regs[g_hdmi.base + reg];
            regs[g_hdmi.base + reg] = 0;
            assert(!stop_transport() && !g_quiesced);
            regs[g_hdmi.base + reg] = saved;
            regs[g_packet.base + kAudioSlotOffset] ^= 1;
            const auto changed = regs;
            trial = {};
            assert(!stop() && !start(rate.hz) && !trial.words && !trial.resets && regs == changed);
            invalidate_link();
            assert(stop() && regs == changed);
            ++cases;
        }

        init();
        trial.fail_dma = true;
        trial.busy_on_dma_error = 100;
        assert(!start(rate.hz) && g_packet_return.pending() && !g_owned);
        trial = {};
        assert(stop() && !trial.resets && trial.words == 9);
        original_packet();
        ++cases;

        init();
        assert(start(rate.hz));
        trial = {};
        trial.busy = 100;
        assert(!stop() && g_packet_return.pending());
        trial = {};
        assert(start(rate.hz) && trial.starts == 1 && trial.words == 18);
        assert(stop());
        original_packet();
        ++cases;

        // Refuse to overwrite any changed word, a rearmed slot, a disabled
        // packet bank, or the same receiver on a different clock.
        for (unsigned change = 0; change < 12; ++change) {
            init();
            assert(start(rate.hz));
            trial = {};
            trial.busy = 100;
            assert(!stop());
            if (change < 9) regs[g_packet.base + kAudioSlotOffset + 4*change] ^= 1;
            if (change == 9) regs[g_hdmi.base + kPacketConfig] |= kAudioSlotMask;
            if (change == 10) regs[g_hdmi.base + kPacketConfig] &= ~kPacketEnable;
            if (change == 11) regs[g_rm.base + kRmOffset] ^= 1;
            const auto snapshot = regs;
            trial = {};
            assert(!stop() && !start(rate.hz) && g_packet_return.pending());
            assert(!trial.words && !trial.resets && !trial.starts && regs == snapshot);
            invalidate_link();
            assert(stop() && !g_packet_return.pending() && regs == snapshot);
            ++cases;
        }
        init();
        assert(start(rate.hz));
        trial = {};
        trial.busy = 100;
        assert(stop_transport() && !g_owned && !g_dma_stuck && g_packet_return.pending());
        trial = {};
        assert(start(rate.hz) && stop_transport() && !g_packet_return.pending());
        original_packet();
        ++cases;

        init();
        assert(start(rate.hz));
        trial = {};
        trial.stuck = true;
        trial.busy = 100;
        assert(!stop_transport() && g_dma_stuck && g_packet_return.pending());
        trial = {};
        assert(!stop_transport() && !g_packet_return.pending() && !start(rate.hz));
        original_packet();
        ++cases;

        // A notification during any delayed data read cancels the retry.
        for (unsigned word = 1; word <= 9; ++word) {
            init();
            assert(start(rate.hz));
            trial = {};
            trial.busy = 100;
            assert(!stop());
            trial = {Event::saved_word, word, true};
            assert(stop() && trial.changed && !trial.stale && !trial.words);
            assert(!g_packet_return.pending());
            ++cases;
        }

        // The same EDID on a fresh connection is still a different owner.
        for (bool reconnect : {false, true}) {
            init();
            assert(start(rate.hz));
            trial = {};
            trial.busy = 100;
            assert(!stop() && g_packet_return.pending());
            invalidate_link();
            if (reconnect) reconnect_sink(port, g_boot_edid, g_boot_edid_length);
            const auto snapshot = regs;
            trial = {};
            trial.changed = true;
            assert(stop() && !g_packet_return.pending());
            assert(!trial.stale && !trial.words && !trial.polls && regs == snapshot);
            ++cases;
        }
        for (unsigned busy : {0, 99, 100, 101, 102}) {
            init();
            assert(start(rate.hz));
            trial = {};
            trial.busy = busy;
            assert(stop() == (busy < 100));
            assert(g_packet_return.pending() == (busy >= 100));
            assert(log_line[0] == log_line[1]);
            assert(trial.polls == (busy < 100 ? busy + 1 : 100));
            assert(trial.sleeps == (busy < 100 ? busy : 100));
            if (busy < 100) {
                assert(trial.words == 9);
                for (unsigned i = 0; i < 9; ++i)
                    assert(regs[g_packet.base + kAudioSlotOffset + 4*i] == 123 + i);
                assert(bool(regs[g_hdmi.base + kPacketConfig] & kAudioSlotMask) == armed);
            } else {
                assert(!trial.words);
                assert(log_line[0].find("restore timed out, status=0x00000014") != std::string::npos);
                trial = {};
                trial.busy = 200;
                assert(!stop() && !start(rate.hz));
                assert(!trial.words && !trial.starts && !trial.resets && trial.polls == 200);
                assert(g_packet_return.pending() && !g_owned);
                trial = {};
                assert(stop() && !g_packet_return.pending());
                assert(trial.words == 9 && !trial.resets && !trial.starts);
                for (unsigned i = 0; i < 9; ++i)
                    assert(regs[g_packet.base + kAudioSlotOffset + 4*i] == 123 + i);
                assert(bool(regs[g_hdmi.base + kPacketConfig] & kAudioSlotMask) == armed);
                assert(stop() && trial.words == 9);
                trial = {};
                assert(start(rate.hz) && stop());
            }
            ++cases;
        }
    }
    std::printf("PASS %u HDMI audio packet and timeout cases\n", cases);
}
