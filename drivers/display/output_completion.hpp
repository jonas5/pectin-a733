// SPDX-License-Identifier: MIT
#pragma once

namespace pectin::hdmi_kms::native {

namespace output {

constexpr operations::Wait window(uint32_t milliseconds) noexcept {
    return {milliseconds + 1, 1, operations::pause_policy::between_attempts};
}

[[nodiscard]] static bool schedule(const MmioRegion& core, bool hdmi, ModeWaits& waits) noexcept {
    constexpr uint32_t control = 0xe8;
    if (!operations::replace_word(core, control, scheduler::mode_request,
                                  hdmi ? scheduler::mode_request : 0)) return false;
    const auto sample = operations::observe_word(core, control, scheduler::mode_active,
        hdmi ? scheduler::mode_active : 0, window(200), kpi_IOSleep);
    const bool ready = sample.status == operations::Status::matched;
    if (sample.count) waits.record(ModeWaits::scheduler, ready);
    return ready;
}

[[nodiscard]] static bool publish_avi(const DisplayPort<MmioRegion>& port,
                                      const avi_image::Image& frame, ModeWaits& waits) noexcept {
    using Slot = calc::AviLocation;
    constexpr auto& resources = bcm2712_resources::hdmi0;
    static_assert(resources.hdmi.size == bcm2712_resources::hdmi1.hdmi.size &&
                  resources.packet.size == bcm2712_resources::hdmi1.packet.size);
    constexpr operations::PacketLayout layout{
        resources.hdmi.size, resources.packet.size, 0xc4, 0xcc,
        Slot::byte_offset, packet::group_bytes, Slot::mask
    };
    constexpr uint32_t enable = packet::configuration_only_bit;
    if (!operations::replace_word(port.hdmi, layout.config, enable, enable)) return false;
    const auto transfer = operations::upload<layout>(port.hdmi, port.packet,
        operations::TrustedImage{frame}, window(50), window(50), kpi_IOSleep);
    if (transfer.inactive.count) waits.record(ModeWaits::avi_idle, transfer.inactive.matched);
    if (transfer.active.count) waits.record(ModeWaits::avi_active, transfer.active.matched);
    return transfer.phase == operations::Phase::complete;
}

[[nodiscard]] static bool align_fifo(const MmioRegion& core, ModeWaits& waits) noexcept {
    constexpr uint32_t control = 0x7c;
    constexpr operations::Strobe request{
        fifo::aggregate_mask & ~fifo::recenter, 0, fifo::recenter, 2, 2000
    };
    uint32_t initial{};
    if (!operations::strobe_word(core, control, request, initial,
            [](uint32_t us) noexcept { kpi_IOSleep(us / 1000); })) return false;

    constexpr auto limit = window(10);
    const auto result = bounded_sample::run(limit.attempts, limit.policy,
        [&]() noexcept { return core.rd32(control); },
        [](uint32_t word) noexcept { return (word & fifo::recenter_done) != 0; },
        [&]() noexcept { kpi_IOSleep(limit.pause_ms); });
    waits.record(ModeWaits::alignment, result.matched);
    return result.matched;
}

} // namespace output

static void complete_output(uint32_t port, const mbox::EdidTiming& t, bool hdmi,
                            const board_mode::Values& values, ModeSetResult& out,
                            SinkPhase before) noexcept {
    const auto& local = state.regions.local(port);
    const auto& shared = state.regions.shared();
    if (!operations::replace_word(local.pixelvalve, 4, 1, 1)) return;

    const auto raster = calc::raster_input(t);
    const uint32_t video_offset = 0x44 + 4 * port;
    const auto start = board_signal::startup(shared.hd.rd32(video_offset),
                                             raster.hpositive, raster.vpositive);
    shared.hd.wr32(video_offset, start);
    shared.hd.wr32(video_offset, start & ~video::blank_pixels);

    if (!output::schedule(local.hdmi, hdmi, out.waits)) return;
    if (hdmi && !output::publish_avi(local, values.frame, out.waits)) return;
    if (!output::align_fifo(local.hdmi, out.waits)) return;

    constexpr auto common = ModeWaits::valve_stop | ModeWaits::scheduler | ModeWaits::alignment;
    constexpr auto avi = ModeWaits::avi_idle | ModeWaits::avi_active;
    const uint8_t required = hdmi ? common | avi : common;
    if (startup_report::assess(true, required, out.waits.checked, out.waits.expired) !=
        startup_report::Status::matched) return;

    const auto after = state.sinks[port].live(mbox::scdc_write, kpi_IOSleep);
    const bool acknowledged = before.success || after.success;
    out.pclk_hz = t.pclk_hz;
    out.hvs_d0 = state.chip == 0x54;
    out.hvs_ctrl0 = shared.hvs.rd32(values.channel.control0);
    out.ok = display_guard::confirmed(true, values.high, acknowledged);
    klog("[pectin:kms] port %u %ux%u %u mHz pixel %u kHz chip %02x div %u mult %u "
         "SCDC required %u accepted %u ctrl0 %08x\n",
         port, t.width, t.height, t.refresh_mhz, t.pclk_hz / 1000, state.chip,
         out.vco_div, out.rm_offset, values.high, acknowledged, out.hvs_ctrl0);
}

} // namespace pectin::hdmi_kms::native
