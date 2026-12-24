#pragma once

#include <stddef.h>
#include <stdint.h>

namespace pectin::hdmi_audio {

bool enabled() noexcept;
void capture_boot_sink(uint32_t port, const uint8_t *edid, size_t length, uint32_t hvs_version,
                       const char *monitor) noexcept;
const char *controller_compatible() noexcept;
const char *sink_name() noexcept;
uint8_t sink_rates() noexcept;
void invalidate_link() noexcept;
void reconnect_sink(uint32_t port, const uint8_t *edid, size_t length) noexcept;
void register_device() noexcept;

bool prepare() noexcept;
void set_wrap_callback(void (*cb)(void *, uint64_t) noexcept, void *ctx) noexcept;
bool irq_active() noexcept;
bool start(uint32_t rate_hz) noexcept;
// stop requires a settled packet. The engine asks only whether transport stopped.
bool stop() noexcept;
bool stop_transport() noexcept;
bool link_ok() noexcept;
bool link_clock_unchanged() noexcept;
bool dma_frame(uint32_t &frame) noexcept;
void log_transport_state(bool hdmi_active) noexcept;
void write_frame(uint32_t frame, int16_t left, int16_t right) noexcept;
void write_barrier() noexcept;

} // namespace pectin::hdmi_audio
