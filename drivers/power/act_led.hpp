#pragma once

// The ACT LED, driven the way the firmware tree's trigger asks.
namespace pectin::led {
bool start() noexcept;
// The SD driver brackets each card request, as Linux's mmc0 trigger sees it.
void sd_request(bool active) noexcept;
} // namespace pectin::led
