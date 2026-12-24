// SPDX-License-Identifier: MIT
#pragma once

// The caller holds the HDMI lock and keeps the selected display list inactive.
#include "io_sync.hpp"
#include "board_mode.hpp"
#include "descriptor_setup.hpp"
#include "level_cycle.hpp"
#include "pixel_pipeline.hpp"
#include "producer_stop.hpp"

namespace pectin::hdmi_kms::native {

static void quiet_output(uint32_t port) noexcept {
    const auto& shared = state.regions.shared();
    const auto& local = state.regions.local(port);
    const auto& valve = local.pixelvalve;
    const auto& hvs = shared.hvs;
    const auto control = scanout_image::channel(state.chip == 0x54, port).control0;

    // Drain and blank even if the last valve request timed out.
    kpi_IOSleep(20);
    local.hdmi.wr32(0xc4, packet::configuration_only_bit);
    constexpr uint32_t blank = video::clear_rgb | video::blank_pixels;
    (void)operations::replace_word(shared.hd, 0x44 + 4 * port, blank, blank);
    kpi_IOSleep(2);

    (void)operations::replace_word(valve, 0, 1, 0);
    (void)operations::replace_word(valve, 0, 2, 2);
    constexpr uint32_t enabled = 1u << 31, reset = 1u << 30;
    if (hvs.rd32(control) & enabled) {
        (void)operations::replace_word(hvs, control, reset, reset);
        (void)operations::replace_word(hvs, control, enabled, 0);
    }
    power_down(local.phy);
    (void)operations::replace_word(local.hdmi, 0x1e4, 1, 0);
    (void)state.sinks[port].retire(mbox::scdc_write, kpi_IOSleep);
}

[[nodiscard]] static bool stop_output(uint32_t port) noexcept {
    if (!state.regions.ready(port)) return false;
    const auto& valve = state.regions.local(port).pixelvalve;
    const auto stopped = producer_stop::stop(port, true, 6, bounded_sample::pause_policy::between_attempts,
        [&]() noexcept { return operations::replace<pixel_pipeline::valve_bytes, 4, 1>(valve, 0); },
        [&]() noexcept { return valve.rd32(4); },
        [](uint32_t word) noexcept { return !(word & 1); },
        []() noexcept { kpi_IOSleep(1); },
        []() noexcept { return true; },
        [port]() noexcept { quiet_output(port); },
        [port]() noexcept {
            state.rate[port] = 0;
            state.firmware[port] = false;
            return true;
        });
    return stopped.status == producer_stop::Status::retired;
}

template<bool Later>
static constexpr auto scaler_setup = [] {
    constexpr auto& setup = hvs_layout::setup;
    constexpr auto priority = scanout_image::priority_offset(Later);
    return descriptor_setup::Configuration<5>{
        bcm2712_resources::hvs.size,
        {scanout_image::global_offset, 1u << 31, setup.global},
        {{priority, setup.priority_0},
         {priority + 4, setup.priority_1},
         {scanout_image::channel(Later, 2).buffer, setup.composite_buffer_2},
         {scanout_image::channel(Later, 1).buffer, setup.composite_buffer_1},
         {scanout_image::channel(Later, 0).buffer, setup.composite_buffer_0}}
    };
}();

[[nodiscard]] static bool select_plane(uint32_t port, const board_mode::Values& values,
                                        ModeSetResult& out) noexcept {
    const auto& hvs = state.regions.shared().hvs;
    const auto& channel = values.channel;
    const descriptor_setup::Target target{port, bcm2712_resources::hvs.size,
        scanout_image::list_base_bytes, scanout_image::capacity, values.slot, channel.head};
    const auto& words = values.plane.words;
    if (!descriptor_setup::valid(target, sizeof(words) / sizeof(words[0]))) return false;
    const bool ready = state.chip == 0x54 ? state.setup.apply<scaler_setup<true>>(hvs)
                                          : state.setup.apply<scaler_setup<false>>(hvs);
    if (!ready || descriptor_setup::publish(hvs, target, words, out.hvs_primary, platform::dsb_sy)
                  != descriptor_setup::Status::ok) return false;

    hvs.wr32(channel.control0, 1u << 30);
    if (!operations::replace_word(hvs, channel.control1, 0x101, 0x100)) return false;
    hvs.wr32(channel.control0, values.plane.control);
    return true;
}

static void start_output(uint32_t port, const mbox::EdidTiming& t, bool hdmi,
                         const board_mode::Values& values, ModeSetResult& out) noexcept {
    if (!state.regions.ready(port)) return;
    // Once programming starts, only a confirmed stop can drop this demand.
    state.rate[port] = t.pclk_hz;
    const auto& shared = state.regions.shared();
    const auto& local = state.regions.local(port);
    const auto& controller = shared.dvp_controller;
    const auto& resource = port ? bcm2712_resources::hdmi1 : bcm2712_resources::hdmi0;
    if (!operations::replace_word(controller, 8, 1u << (3 + port), 0) ||
        !level_cycle(controller, 4, resource.reset_selector, ActiveLevel::high, 10, udelay)) return;
    udelay(10);
    shared.hd.wr32(0, 0);
    if (!operations::replace_word(local.dvp, 0xbc, 2, 2) || !select_plane(port, values, out)) return;

    SinkPhase before{};
    if (values.high) {
        // A live retry is still required regardless of this initial ACK.
        before = state.sinks[port].prepare(t.pclk_hz, values.high, mbox::scdc_write, kpi_IOSleep);
        if (!operations::replace_word(local.hdmi, 0x1e4, 1, 1)) return;
    }
    out.vco_div = values.plan.divider;
    out.rm_offset = values.plan.count;
    if (!power_up(local.phy, local.rm, values.plan) ||
        !pixel_pipeline::core(local.hdmi, local.dvp, values.image) ||
        !pixel_pipeline::valve(local.pixelvalve, values.image.counts) ||
        !pixel_pipeline::colour(local.csc, local.dvp, local.hdmi)) return;
    complete_output(port, t, hdmi, values, out, before);
}

} // namespace pectin::hdmi_kms::native
