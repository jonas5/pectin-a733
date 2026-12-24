#include "hdmi_audio_bcm2712.hpp"
#include "hdmi_audio_format.hpp"
#include "audio_wire.hpp"
#include "generation_sample.hpp"
#include "stream_transaction.hpp"
#include "mai_positions.hpp"
#include "core_positions.hpp"
#include "record_loan.hpp"
#include "dma4_channel.hpp"
#include "bounded_sample.hpp"
#include "bcm2712_resources.hpp"
#include "boot_device.hpp"
#include "hdmi_dma_route.hpp"
#include "platform.hpp"
#include "hdmi_access.hpp"
#include "uart_log.hpp"

namespace pectin::hdmi_audio {
namespace {

namespace banks = bcm2712_resources;

// MAI offsets and active-low gate bits are separate from DT clock selectors.
struct PortRegisters {
    uint64_t hdmi, phy, rate_manager, packets;
    uint32_t mai_offset, clock_gate;
};
constexpr PortRegisters audio_port(const banks::HdmiResources &bank, uint32_t mai_offset,
                                   uint32_t gate) noexcept {
    return {bank.hdmi.base, bank.phy.base, bank.rm.base, bank.packet.base, mai_offset, gate};
}
constexpr PortRegisters kPorts[] = {
    audio_port(banks::hdmi0, 0x10, 1u << 3),
    audio_port(banks::hdmi1, 0x30, 1u << 4),
};
constexpr uint64_t kHdAudio = banks::hd.base;
constexpr uint64_t kDvpClock = banks::dvp_controller.base;
constexpr uint32_t kDvpGateReg = 0x08;
constexpr uint32_t kMaiCtl = 0x00, kMaiThr = 0x04, kMaiFmt = 0x08, kMaiData = 0x0c, kMaiSmp = 0x10;
constexpr uint32_t kChannelMap = 0xa4, kMaiConfig = 0xa8, kAudioPacket = 0xc0;
constexpr uint32_t kPacketConfig = 0xc4, kPacketStatus = 0xcc, kCrp = 0xd0;
constexpr uint32_t kCts0 = 0xd4, kCts1 = 0xd8, kScheduler = 0xe8;
constexpr uint32_t kHotplug = 0x1c8;
constexpr uint32_t kPhyRef = 0x1c, kPhyPost = 0x28, kPhyVco = 0x2c;
constexpr uint32_t kRmOffset = 0x18;
struct MaiImages {
    uint32_t enable, reset, running, c0_thresholds;
    bool valid;
};
constexpr auto kMai = [] {
    MaiImages images{};
    static_assert(kChannels == 2);
    images.valid = mai::pack_thresholds(28, 28, 16, 16, images.c0_thresholds);
    images.enable = mai::enable;
    images.reset = mai::reset | mai::errorf | mai::errore | mai::flush | mai::dlate;
    uint32_t channels{};
    images.valid = images.valid && mai::pack_raw_channel(kChannels, channels);
    images.running = mai::whole_sample | mai::channel_alignment | channels | mai::enable;
    return images;
}();
static_assert(kMai.valid);
constexpr uint32_t kMaiEnable = kMai.enable;

// The two low nibbles route the left and right samples to slots 0 and 1.
constexpr uint32_t kStereoMap = 0x10;
constexpr uint32_t kStereoConfig = 0x0c000003;
constexpr uint32_t kStereoPacket = 0x21002003;
constexpr uint32_t kStartRecovery = 0x01000000u;
constexpr uint32_t kEndRecovery = 0x02000000u;

constexpr uint32_t recovery_request(const PcmRate &rate) noexcept {
    return kStartRecovery | rate.n;
}

static_assert((kStartRecovery & audio_wire::max_parameter) == 0);
static_assert([] {
    for (const auto &rate : kPcmRates) {
        if (!rate.n || rate.n > audio_wire::max_parameter) return false;
        constexpr uint32_t links[] = {25'000'000, 25'200'000, 148'500'000, 600'000'000};
        for (auto link : links) {
            uint32_t cts{};
            if (!hdmi_packets::nearest_cts(link, rate.hz, rate.n, cts) ||
                !audio_wire::valid_recovery(link, rate.hz, rate.n, cts,
                                            audio_wire::Rounding::nearest_cts)) return false;
        }
    }
    return true;
}());

using AudioLocation = pectin::packet::Slot<4, 4>;
constexpr uint32_t kPacketEnable = pectin::packet::configuration_only_bit;
constexpr uint32_t kAudioSlotMask = AudioLocation::mask;
constexpr uint32_t kAudioSlotOffset = AudioLocation::byte_offset;
static_assert(sizeof(AudioInfoFrame) == pectin::packet::group_bytes);

constexpr uint32_t kDmaCs = dma4_channel::cs_offset, kDmaCb = dma4_channel::cb_offset;
constexpr uint32_t kDmaDebug = dma4_channel::debug_offset, kDmaTi = dma4_channel::ti_offset;
constexpr uint32_t kDmaSrc = dma4_channel::src_offset, kDmaSrcInfo = dma4_channel::srci_offset;
constexpr uint32_t kDmaLen = dma4_channel::len_offset, kDmaNext = dma4_channel::next_cb_offset;
constexpr uint32_t kDmaActive = dma4_channel::active_mask, kDmaError = dma4_channel::error_mask;
constexpr uint32_t kDmaOutstanding = dma4_channel::outstanding_transactions_mask;
constexpr uint32_t kDmaReset = 1u << 23;
constexpr uint32_t kDmaProtection = 3u << 8;
constexpr uint32_t kDmaRequestCsFlags = dma4_channel::persistent_policy(~0u);

MmioRegion g_hdmi, g_mai, g_packet, g_clock, g_dma, g_phy, g_rm;
// Pinned for the boot. In particular, a failed DMA reset can never release an active ring.
platform::UncachedDmaRegion g_buffer;
uint32_t g_hvs_version;
uint32_t g_sink_state;
uint32_t g_sink_port;
uint32_t g_dma_config;
const char *g_controller_compatible;
uint8_t g_boot_edid[512];
size_t g_boot_edid_length;
char g_sink_name[32];
uint8_t g_sink_rates, g_iec_rate = 2;
uint32_t g_running_rm, g_running_vco, g_running_sink_state;
restoration::RecordLoan<pectin::packet::words_per_group> g_packet_return;
bool g_quiesced, g_enable_only, g_armed;

constexpr uint32_t kSinkReady = 1u;
constexpr uint32_t kSinkInvalidated = 2u;
constexpr uint32_t kSinkFlags = kSinkReady | kSinkInvalidated;
constexpr uint32_t kSinkGenerationStep = kSinkFlags + 1u;
bool g_owned, g_ungated, g_dma_stuck;

bool sink_ready(uint32_t state) noexcept { return (state & kSinkFlags) == kSinkReady; }

bool current_sink(uint32_t state) noexcept {
    return __atomic_load_n(&g_sink_state, __ATOMIC_ACQUIRE) == state;
}

bool same_stream_link() noexcept {
    return current_sink(g_running_sink_state);
}

// Defer MMIO until the sink generation matches.
struct Sample {
    const MmioRegion &region;
    uint32_t offset;
    uint32_t operator()() const noexcept { return region.rd32(offset); }
};

bool active_link(uint32_t state) noexcept {
    using generation_sample::observation;
    return sink_ready(state) && generation_sample::observe(state, current_sink,
        observation{Sample{g_hdmi, kHotplug}, [](uint32_t word) noexcept { return (word & 1u) != 0; }},
        observation{Sample{g_hdmi, kScheduler}, [](uint32_t word) noexcept {
            return (word & pectin::scheduler::mode_active) != 0;
        }});
}

bool idle_dma(bool report_busy = false) noexcept {
    const auto cb = g_dma.rd32(kDmaCb);
    if (cb != 0 && !report_busy) return false;
    const auto cs = g_dma.rd32(kDmaCs);
    if (cb == 0 && (cs & (kDmaActive | kDmaOutstanding | kDmaError)) == 0) return true;
    if (report_busy) {
        const auto debug = g_dma.rd32(kDmaDebug);
        vlog("[pectin:audio] start rejected: DMA10 busy or faulted, CS=0x%08x CB=0x%08x DEBUG=0x%08x\n",
             cs, cb, debug);
    }
    return false;
}

// A changed sink cancels only work for that stream. DMA shutdown
// must observe the full drain/reset waits even after a disconnect.
enum class WaitScope { stream, shutdown };
using bounded_sample::outcome;
using bounded_sample::sampling_result;

sampling_result wait_bits(WaitScope scope, const MmioRegion &reg, uint32_t offset,
                          uint32_t mask, uint32_t expected, unsigned delay_us) noexcept {
    const auto current = [scope] { return scope == WaitScope::shutdown || same_stream_link(); };
    auto result = bounded_sample::run_while(100, bounded_sample::pause_policy::after_each_mismatch,
        [&] { return reg.rd32(offset); },
        [=](uint32_t value) { return (value & mask) == expected; },
        [=] {
            if (delay_us >= 1000) kpi_IOSleep(delay_us / 1000);
            else kpi_IODelay(delay_us);
        }, current);
    // The final timeout delay can itself span a notification.
    if (!current()) result.status = outcome::cancelled;
    return result;
}

bool enable_audio_clock() noexcept {
    const uint32_t gate = g_clock.rd32(kDvpGateReg);
    if (!same_stream_link()) return false;
    const uint32_t mask = kPorts[g_sink_port].clock_gate;
    g_ungated = (gate & mask) != 0; // Active low
    if (g_ungated) g_clock.wr32(kDvpGateReg, gate & ~mask);
    if (same_stream_link()) return true;
    g_ungated = false;
    return false;
}

void restore_audio_clock() noexcept {
    if (g_ungated && active_link(g_running_sink_state)) {
        const auto gate = g_clock.rd32(kDvpGateReg);
        if (same_stream_link()) g_clock.wr32(kDvpGateReg, gate | kPorts[g_sink_port].clock_gate);
    }
    g_ungated = false;
}

// All mutating paths hold the same lock as the mode setter. Notifications
// may still invalidate the generation between any two observations.
bool packet_link() noexcept {
    return active_link(g_running_sink_state) && link_clock_unchanged();
}

bool slot_config(bool enabled, uint32_t &config) noexcept {
    if (!same_stream_link()) return false;
    config = g_hdmi.rd32(kPacketConfig);
    return same_stream_link() && (config & kPacketEnable) &&
           bool(config & kAudioSlotMask) == enabled;
}

bool change_slot(bool before, bool after) noexcept {
    uint32_t config;
    if (!packet_link() || !slot_config(before, config)) return false;
    g_hdmi.wr32(kPacketConfig, after ? AudioLocation::enable(config) : AudioLocation::disable(config));
    return slot_config(after, config);
}

// Read the complete opaque record, including unused bytes. A control bit
// alone cannot distinguish an audio packet from the prior owner's data.
bool read_packet(bool enabled, AudioInfoFrame &info) noexcept {
    uint32_t config;
    if (!packet_link() || !slot_config(enabled, config)) return false;
    for (unsigned i = 0; i < pectin::packet::words_per_group; ++i) {
        if (!same_stream_link()) return false;
        info.words[i] = g_packet.rd32(kAudioSlotOffset + i * sizeof(uint32_t));
    }
    return slot_config(enabled, config) && packet_link();
}

bool expected_packet(AudioInfoFrame &info) noexcept {
    return read_packet(g_armed, info) &&
           g_packet_return.matches(g_running_sink_state, info.words, g_armed);
}

bool set_loan_enabled(bool enabled) noexcept {
    if (!change_slot(g_armed, enabled)) return false;
    g_armed = enabled;
    return g_packet_return.report_enabled(g_running_sink_state, enabled);
}

bool take_audio_slot() noexcept {
    if (!same_stream_link()) return false;
    const auto config = g_hdmi.rd32(kPacketConfig);
    const bool armed = (config & kAudioSlotMask) != 0;
    AudioInfoFrame before, parked;
    if (!(config & kPacketEnable) || !read_packet(armed, before) ||
        !change_slot(armed, false)) return false;
    const auto idle = wait_bits(WaitScope::stream, g_hdmi, kPacketStatus, kAudioSlotMask, 0, 1000);
    bool unchanged = read_packet(false, parked);
    for (unsigned i = 0; unchanged && i < pectin::packet::words_per_group; ++i)
        unchanged = before.words[i] == parked.words[i];
    if (!unchanged || idle.status != outcome::matched) {
        // Only undo the flag change if the packet is intact. Never rearm on retry.
        if (armed && !(unchanged && change_slot(false, true)) && same_stream_link()) {
            g_enable_only = g_packet_return.note_missing(g_running_sink_state);
        }
        return false;
    }
    return g_packet_return.capture(g_running_sink_state, parked.words, armed);
}

// Track only confirmed writes so a retry can detect a change of ownership.
bool write_packet(const AudioInfoFrame &info) noexcept {
    AudioInfoFrame observed;
    if (g_armed || !expected_packet(observed)) return false;
    for (unsigned i = 0; i < pectin::packet::words_per_group; ++i) {
        uint32_t config;
        if (!slot_config(false, config)) return false;
        const auto offset = kAudioSlotOffset + i * sizeof(uint32_t);
        g_packet.wr32(offset, info.words[i]);
        if (!same_stream_link() || g_packet.rd32(offset) != info.words[i] ||
            !same_stream_link() || !g_packet_return.report_word(g_running_sink_state, i, info.words[i]))
            return false;
    }
    return expected_packet(observed);
}

namespace transaction = pectin::audio::stream_transaction;
constexpr uint32_t kMaiBytes = kMaiSmp + sizeof(uint32_t);
constexpr uint32_t kAudioCoreBytes = 0x200;
constexpr transaction::Endpoints stereo_registers{
    .divider = {0, kMaiSmp}, .control = {0, kMaiCtl}, .format = {0, kMaiFmt},
    .thresholds = {0, kMaiThr}, .config = {1, kMaiConfig}, .mapping = {1, kChannelMap},
    .packet = {1, kAudioPacket}, .recovery = {1, kCrp}, .cts0 = {1, kCts0}, .cts1 = {1, kCts1},
};

bool restore_audio_info_frame() noexcept {
    AudioInfoFrame original, observed;
    if (!g_packet_return.saved(g_running_sink_state, original.words)) return false;
    if (!g_quiesced) {
        // The slot can change owners without a generation change. Never disable a foreign packet.
        if (!g_owned || !expected_packet(observed) || !set_loan_enabled(false)) return false;
        const auto stopped = transaction::quiesce<kMaiBytes, kAudioCoreBytes, stereo_registers>(
            g_mai, g_hdmi, same_stream_link, kMai.reset, kEndRecovery);
        // Retirement after the final store must not repeat the shutdown.
        if (stopped.step != 2) return false;
        g_quiesced = true;
    }
    if (!packet_link()) return false;
    // A retry may find the flag already restored. Do not disable it again.
    if (!g_armed) {
        uint32_t config;
        if (!slot_config(false, config)) return false;
        const auto idle = wait_bits(WaitScope::stream, g_hdmi, kPacketStatus, kAudioSlotMask, 0, 1000);
        if (idle.status == outcome::exhausted) {
            vlog("[pectin:audio] firmware audio InfoFrame restore timed out, status=0x%08x\n",
                 idle.sample);
            return false;
        }
        if (idle.status != outcome::matched || !write_packet(original)) return false;
        if (g_packet_return.original_enabled(g_running_sink_state) && !set_loan_enabled(true)) return false;
    }
    if (!expected_packet(observed) ||
        !g_packet_return.finish(g_running_sink_state, observed.words, g_armed)) return false;
    return true;
}

bool finish_packet_return() noexcept {
    if (!g_packet_return.pending()) return true;
    if (g_enable_only) {
        uint32_t config;
        if (packet_link() && slot_config(true, config))
            (void)g_packet_return.finish_missing(g_running_sink_state, true);
    } else {
        (void)restore_audio_info_frame();
    }
    (void)g_packet_return.retire_if_changed(__atomic_load_n(&g_sink_state, __ATOMIC_ACQUIRE));
    if (g_packet_return.pending()) return false;
    restore_audio_clock();
    return true;
}

bool enable_audio_info_frame() noexcept {
    const auto idle = wait_bits(WaitScope::stream, g_hdmi, kPacketStatus, kAudioSlotMask, 0, 1000);
    if (idle.status != outcome::matched || !write_packet(stereo_info_frame()) ||
        !set_loan_enabled(true)) return false;
    const auto started = wait_bits(WaitScope::stream, g_hdmi, kPacketStatus, kAudioSlotMask, kAudioSlotMask, 1000);
    AudioInfoFrame observed;
    return started.status == outcome::matched && expected_packet(observed);
}

uint32_t mai_thresholds() noexcept {
    if (g_hvs_version == 0x54) return (0x10u << 23) | (0x10u << 15) | (0x1cu << 7) | 0x1cu;
    return kMai.c0_thresholds;
}

} // namespace

bool enabled() noexcept {
    int pi = 0, audio = 1;
    (void)kpi_PE_parse_boot_argn("pectin_hdmi_audio", &audio, sizeof(audio));
    return kpi_PE_parse_boot_argn("pectin_pi5", &pi, sizeof(pi)) && pi == 1 && audio != 0;
}

void capture_boot_sink(uint32_t port, const uint8_t *edid, size_t length, uint32_t hvs_version,
                       const char *monitor) noexcept {
    if (!enabled() || port >= sizeof(kPorts) / sizeof(kPorts[0]) || length > sizeof(g_boot_edid)) return;
    const uint8_t rates = edid_lpcm_rates(edid, length);
    if ((hvs_version != 0x53 && hvs_version != 0x54) || rates == 0) {
        klog("[pectin:audio] HDMI%u EDID/capability or HVS revision unsupported\n", port);
        return;
    }
    g_sink_port = port;
    g_hvs_version = hvs_version;
    g_sink_rates = rates;
    mem_copy(g_boot_edid, edid, length);
    g_boot_edid_length = length;
    for (size_t i = 0; i + 1 < sizeof(g_sink_name) && monitor[i]; ++i) g_sink_name[i] = monitor[i];
    __atomic_store_n(&g_sink_state, kSinkReady, __ATOMIC_RELEASE);
}

const char *sink_name() noexcept { return g_sink_name[0] ? g_sink_name : "HDMI"; }
const char *controller_compatible() noexcept { return g_controller_compatible; }
uint8_t sink_rates() noexcept { return g_sink_rates; }

void invalidate_link() noexcept {
    const uint32_t previous = __atomic_fetch_or(&g_sink_state, kSinkInvalidated, __ATOMIC_RELEASE);
    if (sink_ready(previous)) vlog("[pectin:audio] display hot-plug invalidated the HDMI%u link\n", g_sink_port);
}

void reconnect_sink(uint32_t port, const uint8_t *edid, size_t length) noexcept {
    uint32_t previous = __atomic_load_n(&g_sink_state, __ATOMIC_ACQUIRE);
    if ((previous & kSinkReady) == 0) return; // No audio sink was captured at boot.
    if (port != g_sink_port || !edid || length == 0 || length > sizeof(g_boot_edid)) {
        invalidate_link();
        return;
    }
    bool same_edid = length == g_boot_edid_length;
    for (size_t i = 0; same_edid && i < length; ++i) same_edid = edid[i] == g_boot_edid[i];
    if (same_edid && sink_ready(previous)) return;
    if (!same_edid) {
        const uint8_t rates = edid_lpcm_rates(edid, length);
        if (rates == 0) {
            invalidate_link();
            return;
        }
        invalidate_link();
        previous = __atomic_load_n(&g_sink_state, __ATOMIC_ACQUIRE);
        g_sink_rates = rates;
        mem_copy(g_boot_edid, edid, length);
        g_boot_edid_length = length;
    }
    const uint32_t generation = (previous & ~kSinkFlags) + kSinkGenerationStep;
    if (__atomic_compare_exchange_n(&g_sink_state, &previous, generation | kSinkReady,
                                    false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        vlog("[pectin:audio] HDMI%u %s (rates=0x%02x)\n", g_sink_port,
             same_edid ? "reconnected with the same EDID" : "hot-plugged with new EDID",
             g_sink_rates);
    }
}

bool link_ok() noexcept {
    return active_link(__atomic_load_n(&g_sink_state, __ATOMIC_ACQUIRE));
}

bool link_clock_unchanged() noexcept {
    using generation_sample::observation;
    return generation_sample::observe(g_running_sink_state, current_sink,
        observation{Sample{g_rm, kRmOffset}, [](uint32_t word) noexcept { return word == g_running_rm; }},
        observation{Sample{g_phy, kPhyVco}, [](uint32_t word) noexcept { return word == g_running_vco; }});
}

static void (*g_wrap_cb)(void *, uint64_t) noexcept = nullptr;
static void *g_wrap_ctx = nullptr;
static bool g_dma_irq_enabled = false;
#ifndef PECTIN_HDMI_AUDIO_HOST_TEST
static IOService *g_dma_irq_nub = nullptr;
static constexpr unsigned kDma10IntId = 122u; /* BCM2712 DMA40 ch10 GIC SPI 90 */
static constexpr uint32_t kDmaInt = 1u << 2;

static int64_t dma10_relay(bool enable) noexcept {
    register uint64_t x0 __asm__("x0") = 0x77770008ULL;
    register uint64_t x1 __asm__("x1") = kDma10IntId;
    register uint64_t x2 __asm__("x2") = enable ? 1u : 0u;
    __asm__ volatile("hvc #0" : "+r"(x0) : "r"(x1), "r"(x2) : "memory");
    return static_cast<int64_t>(x0);
}

static void dma10_irq_handler(OSObject *, void *, IOService *, int) noexcept {
    const uint32_t cs = g_dma.rd32(kDmaCs);
    if ((cs & kDmaInt) != 0u) {
        g_dma.wr32(kDmaCs, (cs & ~kDmaError) | kDmaInt);
        const uint64_t ts = kpi_mach_absolute_time();
        if (auto *cb = __atomic_load_n(&g_wrap_cb, __ATOMIC_ACQUIRE)) {
            cb(__atomic_load_n(&g_wrap_ctx, __ATOMIC_RELAXED), ts);
        }
    }
}

static void setup_dma10_irq() noexcept {
    if (g_dma_irq_enabled) return;
    IORegistryEntry *entry = kpi_IOBSDRegistryEntryForDeviceTree("/arm-io/dma10");
    if (!entry) return;
    g_dma_irq_nub = static_cast<IOService *>(kpi_OSMetaClassBase_metaCast(entry, "IOService"));
    if (!g_dma_irq_nub) {
        kpi_OSObject_release(reinterpret_cast<const OSObject *>(entry));
        return;
    }
    auto *owner = reinterpret_cast<OSObject *>(g_dma_irq_nub);
    if (kpi_IOService_registerInterrupt(g_dma_irq_nub, 0, owner, dma10_irq_handler, nullptr) != kIOReturnSuccess) return;
    if (kpi_IOService_enableInterrupt(g_dma_irq_nub, 0) != kIOReturnSuccess || dma10_relay(true) != 0) {
        (void)kpi_IOService_unregisterInterrupt(g_dma_irq_nub, 0);
        return;
    }
    g_dma_irq_enabled = true;
    klog("[pectin:audio] DMA10 wrap interrupt enabled (GIC INTID=%u)\n", kDma10IntId);
}
#else
static void setup_dma10_irq() noexcept {}
#endif

void set_wrap_callback(void (*cb)(void *, uint64_t) noexcept, void *ctx) noexcept {
    __atomic_store_n(&g_wrap_ctx, ctx, __ATOMIC_RELAXED);
    __atomic_store_n(&g_wrap_cb, cb, __ATOMIC_RELEASE);
}

bool irq_active() noexcept { return g_dma_irq_enabled; }

bool prepare() noexcept {
    if (!sink_ready(__atomic_load_n(&g_sink_state, __ATOMIC_ACQUIRE))) return false;
    uint32_t dma_request = 0;
    g_controller_compatible = bootdev::hdmi_audio_route(g_sink_port, dma_request);
    if (!g_controller_compatible) {
        klog("[pectin:audio] HDMI%u DMA40 route unavailable in firmware device tree\n", g_sink_port);
        return false;
    }
    const PortRegisters &port = kPorts[g_sink_port];
    if (!g_hdmi.map(port.hdmi, kAudioCoreBytes) || !g_mai.map(kHdAudio + port.mai_offset, kMaiBytes) ||
        !g_packet.map(port.packets, kAudioSlotOffset + sizeof(AudioInfoFrame)) ||
        !g_clock.map(kDvpClock, 0x0c) ||
        !g_dma.map(hdmi_dma::registers.address, static_cast<uint32_t>(hdmi_dma::registers.size)) ||
        !g_phy.map(port.phy, kPhyVco + sizeof(uint32_t)) || !g_rm.map(port.rate_manager, kRmOffset + sizeof(uint32_t)) ||
        !link_ok() || !idle_dma() || (g_hdmi.rd32(kPacketConfig) & kPacketEnable) == 0 ||
        !g_buffer.alloc(kDmaBytes + sizeof(DmaControlBlock), kHostPageSize)) return false;
    setup_dma10_irq();
    DmaControlBlock block{};
    const uint64_t fifo = kHdAudio + port.mai_offset + kMaiData;
    const uint32_t dreq = dma_request & 31u;
    if (!dma_block(g_buffer.phys, g_buffer.phys + kDmaBytes, fifo, dreq, block, g_dma_irq_enabled)) {
        g_buffer.release();
        return false;
    }
    g_dma_config = kDmaProtection | (dma_request & kDmaRequestCsFlags);
    klog("[pectin:audio] HDMI%u %s: DMA10 DREQ=%u FIFO=0x%llx\n",
         g_sink_port, g_controller_compatible, dreq, static_cast<unsigned long long>(fifo));
    mem_copy(reinterpret_cast<void *>(g_buffer.uncached_va + kDmaBytes), &block, sizeof(block));
    for (uint32_t i = 0; i < kRingFrames; ++i) write_frame(i, 0, 0);
    write_barrier();
    return true;
}

static bool stop_locked() noexcept;

namespace {
struct StereoStart {
    const PcmRate &rate;
    uint32_t cts, tmds;
    bool configured = false;

    bool current() const noexcept { return same_stream_link(); }
    bool link_matches() const noexcept {
        if (active_link(g_running_sink_state) && link_clock_unchanged()) return true;
        vlog("[pectin:audio] start rejected: HDMI%u link or clock changed before %s\n",
             g_sink_port, configured ? "DMA" : "MAI setup");
        return false;
    }
    bool program() noexcept {
        const transaction::Words settings{
            .divider = rate.mai_divider, .reset = kMai.reset, .run = kMai.running,
            .format = rate.mai_format(), .thresholds = mai_thresholds(),
            .config = kStereoConfig, .mapping = kStereoMap,
            .packet = kStereoPacket, .recovery_n = recovery_request(rate), .cts = cts,
        };
        const auto result = transaction::setup<kMaiBytes, kAudioCoreBytes, stereo_registers>(
            g_mai, g_hdmi, same_stream_link, settings);
        configured = result.status == operations::Status::complete;
        return configured;
    }
    bool verify_packet() const noexcept { return enable_audio_info_frame(); }
    bool publish() const noexcept {
        g_dma.wr32(kDmaCb, static_cast<uint32_t>((g_buffer.phys + kDmaBytes) >> 5));
        return true;
    }
    bool enable() const noexcept {
        g_dma.wr32(kDmaCs, g_dma_config | kDmaActive);
        return true;
    }
    bool poll_active() const noexcept {
        const auto state = wait_bits(WaitScope::stream, g_dma, kDmaCs,
                                     kDmaError | kDmaActive, kDmaActive, 10);
        if (state.status == outcome::exhausted) {
            const auto cb = g_dma.rd32(kDmaCb);
            const auto debug = g_dma.rd32(kDmaDebug);
            vlog("[pectin:audio] start rejected: DMA10 did not start, CS=0x%08x CB=0x%08x DEBUG=0x%08x\n",
                 state.sample, cb, debug);
        }
        return state.status == outcome::matched;
    }
    void report() const noexcept {
        vlog("[pectin:audio] HDMI%u DMA channel 10 started, PCM=%u Hz TMDS=%u Hz\n", g_sink_port, rate.hz, tmds);
    }
    void cleanup() const noexcept { (void)stop_locked(); }
};
} // namespace

bool start(uint32_t rate_hz) noexcept {
    hdmi_access::Guard lock;
    if (!lock) return false;
    const uint32_t sink_state = __atomic_load_n(&g_sink_state, __ATOMIC_ACQUIRE);
    if (g_owned || g_dma_stuck || !g_buffer.valid()) {
        vlog("[pectin:audio] start rejected: owned=%u dma_stuck=%u ring=%u\n",
             g_owned ? 1u : 0u, g_dma_stuck ? 1u : 0u, g_buffer.valid() ? 1u : 0u);
        return false;
    }
    // Resolve the previous loan before replacing its generation or saved bytes.
    if (!finish_packet_return()) return false;
    g_enable_only = g_quiesced = g_armed = false;
    if (!sink_ready(sink_state)) {
        vlog("[pectin:audio] start rejected: HDMI%u sink state=0x%x\n", g_sink_port, sink_state);
        return false;
    }
    uint32_t link[2];
    if (!generation_sample::collect(sink_state, current_sink, link,
            Sample{g_hdmi, kHotplug}, Sample{g_hdmi, kScheduler})) return false;
    const auto &[hpd, sched] = link;
    if ((hpd & 1u) == 0 || (sched & pectin::scheduler::mode_active) == 0) {
        vlog("[pectin:audio] start rejected: inactive HDMI%u link, HPD=0x%08x SCHED=0x%08x\n", g_sink_port,
             hpd, sched);
        return false;
    }

    uint32_t transmitter[5];
    if (!generation_sample::collect(sink_state, current_sink, transmitter,
            Sample{g_hdmi, kPacketConfig}, Sample{g_rm, kRmOffset},
            Sample{g_phy, kPhyRef}, Sample{g_phy, kPhyPost}, Sample{g_phy, kPhyVco})) return false;
    const auto &[config, rm, ref, post, vco] = transmitter;
    const uint32_t tmds = tmds_clock(rm, vco, ref, post);
    if (!idle_dma(/*report_busy=*/true)) return false;
    if ((config & kPacketEnable) == 0) {
        vlog("[pectin:audio] start rejected: HDMI%u packet RAM disabled\n", g_sink_port);
        return false;
    }
    const PcmRate *rate = supported_rate(g_sink_rates, rate_hz);
    if (!rate) {
        vlog("[pectin:audio] start rejected: PCM rate %u Hz unavailable\n", rate_hz);
        return false;
    }
    uint32_t cts = 0;
    if (!hdmi_packets::nearest_cts(tmds, rate->hz, rate->n, cts)) {
        vlog("[pectin:audio] start rejected: invalid HDMI%u clock for audio\n", g_sink_port);
        return false;
    }
    g_running_sink_state = sink_state;
    g_running_rm = rm;
    g_running_vco = vco;
    if (!active_link(g_running_sink_state) || !link_clock_unchanged()) {
        vlog("[pectin:audio] start rejected: HDMI%u link or clock changed during probe\n", g_sink_port);
        return false;
    }
    if (!enable_audio_clock()) return false;
    const uint32_t mai = g_mai.rd32(kMaiCtl);
    if ((mai & kMaiEnable) != 0) {
        vlog("[pectin:audio] start rejected: HDMI%u MAI already enabled, CTL=0x%08x\n", g_sink_port, mai);
        restore_audio_clock();
        return false;
    }
    if (!take_audio_slot()) {
        restore_audio_clock();
        return false;
    }
    g_owned = true;
    __atomic_store_n(&g_iec_rate, rate->iec_code, __ATOMIC_RELAXED);
    for (uint32_t i = 0; i < kRingFrames; ++i) write_frame(i, 0, 0);
    write_barrier();
    StereoStart stream{*rate, cts, tmds};
    return transaction::start(stream);
}

static bool stop_locked() noexcept {
    if (!g_owned) return finish_packet_return() && !g_dma_stuck;
    if (g_dma.rd32(kDmaCb) != 0 || !idle_dma()) {
        g_dma.wr32(kDmaCs, g_dma_config);
        (void)wait_bits(WaitScope::shutdown, g_dma, kDmaCs, kDmaOutstanding, 0, 10);
        g_dma.wr32(kDmaCs, kDmaProtection);
        g_dma.wr32(kDmaDebug, g_dma.rd32(kDmaDebug) | kDmaReset);
        const bool cb_cleared =
            wait_bits(WaitScope::shutdown, g_dma, kDmaCb, ~0u, 0, 10).status == outcome::matched;
        g_dma_stuck = !cb_cleared || !idle_dma();
    }
    const bool returned = finish_packet_return();
    g_owned = false;
    if (g_dma_stuck) vlog("[pectin:audio] DMA stop failed, keeping ring pinned\n");
    return returned && !g_dma_stuck;
}

bool stop() noexcept {
    hdmi_access::Guard lock;
    return lock && stop_locked();
}

bool stop_transport() noexcept {
    hdmi_access::Guard lock;
    if (!lock) return false;
    if (stop_locked()) return true;
    // The timer is already cancelled. Let the engine leave its running state
    // when the transport is down, even if a packet still needs a retry.
    if (g_dma_stuck || g_owned || !g_packet_return.pending() ||
        (!g_enable_only && !g_quiesced)) return false;
    vlog("[pectin:audio] transport stopped, packet return pending\n");
    return true;
}

bool dma_frame(uint32_t &frame) noexcept {
    if ((g_dma.rd32(kDmaCs) & (kDmaActive | kDmaError)) != kDmaActive) return false;
    const uint32_t source = g_dma.rd32(kDmaSrc);
    const uint32_t info = g_dma.rd32(kDmaSrcInfo);
    const uint64_t pos = dma4_channel::source_address(source, info);
    if (pos < g_buffer.phys || pos > g_buffer.phys + kDmaBytes) return false;
    // An end-of-descriptor read before reload still belongs to the old loop.
    const uint64_t index = (pos - g_buffer.phys) / (kChannels * sizeof(uint32_t));
    frame = index == kRingFrames ? kRingFrames - 1 : static_cast<uint32_t>(index);
    return true;
}

void log_transport_state(bool hdmi_active) noexcept {
    const uint32_t cs = g_dma.rd32(kDmaCs);
    const uint32_t cb = g_dma.rd32(kDmaCb);
    const uint32_t debug = g_dma.rd32(kDmaDebug);
    const uint32_t ti = g_dma.rd32(kDmaTi);
    const uint32_t src = g_dma.rd32(kDmaSrc);
    const uint32_t srci = g_dma.rd32(kDmaSrcInfo);
    const uint32_t length = g_dma.rd32(kDmaLen);
    const uint32_t next = g_dma.rd32(kDmaNext);
    // DMA belongs to the channel. The MAI snapshot belongs to this stream only.
    uint32_t stream[5];
    const bool read_mai = hdmi_active && active_link(g_running_sink_state) &&
        generation_sample::collect(g_running_sink_state, current_sink, stream,
            Sample{g_mai, kMaiCtl}, Sample{g_mai, kMaiThr}, Sample{g_mai, kMaiFmt},
            Sample{g_mai, kMaiSmp}, Sample{g_hdmi, kPacketStatus});
    vlog("[pectin:audio] DMA10 fault CS=%08x CB=%08x DEBUG=%08x TI=%08x SRC=%08x SRCI=%08x LEN=%08x NEXT=%08x\n",
         cs, cb, debug, ti, src, srci, length, next);
    if (!read_mai || !same_stream_link()) return;
    const auto &[ctl, threshold, format, divider, packets] = stream;
    vlog("[pectin:audio] HDMI%u fault MAI_CTL=%08x THR=%08x FMT=%08x SMP=%08x PACKET_STATUS=%08x\n", g_sink_port,
         ctl, threshold, format, divider, packets);
}

void write_frame(uint32_t frame, int16_t left, int16_t right) noexcept {
    auto *ring = reinterpret_cast<volatile uint32_t *>(g_buffer.uncached_va);
    const uint8_t iec_rate = __atomic_load_n(&g_iec_rate, __ATOMIC_RELAXED);
    ring[frame * kChannels] = subframe(left, frame, 0, iec_rate);
    ring[frame * kChannels + 1] = subframe(right, frame, 1, iec_rate);
}

void write_barrier() noexcept {
    platform::dsb_sy();
}

} // namespace pectin::hdmi_audio
