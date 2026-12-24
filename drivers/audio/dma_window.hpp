// SPDX-License-Identifier: MIT
#ifndef DMA_WINDOW_HPP
#define DMA_WINDOW_HPP

#include <stdint.h>

namespace dma_window {

struct Window {
    uint64_t address, size;
};

struct Layout {
    uint32_t first_channel;
    uint64_t stride;
};

constexpr bool eligible(uint32_t channel, uint32_t mask) noexcept {
    return channel < 32 && (mask & (uint32_t{1} << channel)) != 0;
}

constexpr Window channel_window(Window controller, Layout layout,
                                uint32_t channel, uint32_t mask) noexcept {
    if (!eligible(channel, mask) || channel < layout.first_channel ||
        layout.stride == 0 || controller.size == 0 ||
        controller.size > UINT64_MAX - controller.address) {
        return {};
    }

    // Count complete slots before multiplying. The checked controller end
    // then bounds both the offset and its sum with the base address.
    const uint64_t slot = channel - layout.first_channel;
    if (slot >= controller.size / layout.stride) {
        return {};
    }

    return {controller.address + slot * layout.stride, layout.stride};
}

} // namespace dma_window

#endif
