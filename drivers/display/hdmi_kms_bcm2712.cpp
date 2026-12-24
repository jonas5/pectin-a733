// SPDX-License-Identifier: MIT
#include "hdmi_kms_bcm2712.hpp"
#include "platform.hpp"
#include "vma2_kpi.hpp"
#include "hdmi_access.hpp"
#include "io_sync.hpp"
#include "display_apertures.hpp"
#include "clock_demand.hpp"
#include "board_mode.hpp"
#include "descriptor_setup.hpp"
#include "hvs_plane.hpp"
#include "phy_sequence.hpp"
#include "output_signal.hpp"
#include "pixel_pipeline.hpp"
#include "ordered_ops.hpp"
#include "packet_transfer.hpp"
#include "paired_start.hpp"
#include "producer_stop.hpp"
#include "receiver_gate.hpp"
#include "sink_handshake.hpp"
#include "startup_report.hpp"

namespace pectin::hdmi_kms::native {

// Both ports share a lock. A missing firmware rate does not mean the port is idle.
struct State {
    DisplayApertures<MmioRegion> regions;
    SinkHandshake sinks[2]{SinkHandshake{0}, SinkHandshake{1}};
    descriptor_setup::Setup<5> setup;
    uint32_t rate[2]{};
    bool firmware[2]{};
    uint8_t chip{};
};
static constinit State state{};

namespace device = bcm2712_resources;
namespace link = phy_sequence;
static_assert(sizeof(calc::kLaneProfiles) / sizeof(calc::kLaneProfiles[0]) ==
              sizeof(transmit_values::ceilings) / sizeof(transmit_values::ceilings[0]));

static_assert(device::hdmi0.reset_selector < 32 && device::hdmi1.reset_selector < 32 &&
              device::hdmi0.reset_selector != device::hdmi1.reset_selector);
static_assert(device::pixelvalve0.size >= pixel_pipeline::valve_bytes &&
              device::pixelvalve1.size >= pixel_pipeline::valve_bytes);
static_assert(device::hdmi0.phy.size == device::hdmi1.phy.size &&
              device::hdmi0.rm.size == device::hdmi1.rm.size);
constexpr static_program::Limits tx{device::hdmi0.phy.size, device::hdmi0.rm.size,
                                    link::slots, link::max_total_us};
constexpr static_program::Limits off{tx.a_bytes, tx.b_bytes, 0, 0};
static_assert(!static_program::valid({tx.a_bytes, tx.b_bytes, tx.payload_count,
                                      tx.max_total_us - 1}, link::enable));

static_assert([] {
    constexpr const device::HdmiResources* ports[] = {&device::hdmi0, &device::hdmi1};
    for (const auto* port : ports) {
        if (port->hdmi.size < pixel_pipeline::hdmi_bytes ||
            port->dvp.size < pixel_pipeline::dvp_bytes ||
            port->csc.size < pixel_pipeline::csc_bytes) return false;
    }
    // Only the two output gates may be written twice. A multiword
    // calibration must not overlap any other operation.
    using static_program::Tag;
    unsigned hits[2][tx.a_bytes / 4 + tx.b_bytes / 4]{};
    for (const auto& op : link::enable) {
        if (op.tag == Tag::sleep_ms) continue;
        const unsigned bank = op.bank == static_program::Bank::a ? 0 : 1;
        const auto count = op.tag == Tag::block ? op.words.size() : 1u;
        for (size_t i = 0; i != count; ++i) {
            const size_t index = op.offset / 4 + i;
            const bool gate = !bank && index < 2;
            if (gate && op.tag != Tag::write) return false;
            if (++hits[bank][index] > (gate ? 2u : 1u)) return false;
        }
    }
    return hits[0][0] == 2 && hits[0][1] == 2;
}());

static void power_down(const MmioRegion& phy) noexcept {
    constexpr auto unused = [](uint32_t) {};
    (void)static_program::run<off, link::disable>(phy, phy, unused, unused);
}

[[nodiscard]] static bool power_up(const MmioRegion& phy, const MmioRegion& rm,
                                   const transmit_values::Plan& plan) noexcept {
    const auto& lane = calc::kLaneProfiles[plan.profile];
    uint32_t payload[link::slots]{};
    payload[link::clock_lane] = lane.clock;
    payload[link::data] = lane.data;
    payload[link::mode] = plan.word_mode;
    payload[link::count] = plan.count_word;
    payload[link::divider] = plan.divider_word;
    return static_program::run<tx, link::enable>(phy, rm, payload, udelay, kpi_IOSleep);
}

} // namespace pectin::hdmi_kms::native

// Keep both ports under a single lock and one shared clock reservation.
#include "output_completion.hpp"
#include "output_engine.hpp"
#include "display_session.hpp"
