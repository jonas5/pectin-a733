// SPDX-License-Identifier: MIT
#include <stddef.h>
#include <stdint.h>

namespace pectin::hdmi_kms {

static bool display_boot_enabled(auto &scope) noexcept {
    uint32_t value = 0;
    return !scope.read_boot_u32("pi5_kms", value) || value != 0;
}

bool is_supported() noexcept {
    auto scope = acquire_display_manager();
    const bool enable = display_boot_enabled(scope);
    return scope.bank().query(enable);
}

bool disable_port(uint32_t port, bool *began) noexcept {
    auto scope = acquire_display_manager();
    const bool enable = display_boot_enabled(scope);
    const bool admitted = scope.bank().request(enable, port);
    if (began) *began = admitted;
    return admitted && scope.stop(port);
}

bool set_mode(uint32_t port, const mbox::EdidTiming &timing, uint64_t fb_pa,
              uint32_t fb_stride, uint32_t dlist_slot, bool is_hdmi,
              bool scdc_supported, ModeSetResult &out,
              void (*before_program)() noexcept) noexcept {
    auto scope = acquire_display_manager();
    auto *bytes = reinterpret_cast<unsigned char *>(&out);
    for (size_t i = 0; i < sizeof(out); ++i) {
        bytes[i] = 0;
    }

    const bool enable = display_boot_enabled(scope);
    if (!scope.bank().request(enable, port)) {
        return false;
    }

    // The callback may change the caller's timing while apply is in progress.
    const mbox::EdidTiming stable_timing = timing;
    return scope.apply(port, stable_timing, fb_pa, fb_stride, dlist_slot,
                       is_hdmi, scdc_supported, out, before_program);
}

} // namespace pectin::hdmi_kms
