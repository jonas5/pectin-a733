// SPDX-License-Identifier: MIT
#pragma once

#include "../display/ordered_ops.hpp"

namespace pectin::audio::stream_transaction {

struct Endpoints {
    operations::Address divider, control, format, thresholds;
    operations::Address config, mapping, packet, recovery, cts0, cts1;
};

struct Words {
    uint32_t divider, reset, run, format, thresholds;
    uint32_t config, mapping, packet, recovery_n, cts;
};

template<uint64_t FirstBytes, uint64_t SecondBytes, Endpoints at>
[[nodiscard]] constexpr operations::Progress setup(
    const auto& first, const auto& second, auto&& current, const Words& words) noexcept {
    const uint32_t values[] = {
        words.divider, words.reset, words.run, words.format, words.thresholds,
        words.config, words.mapping, words.packet, words.recovery_n, words.cts, words.cts
    };
    return operations::write_plan<FirstBytes, SecondBytes,
        at.divider, at.control, at.control, at.format, at.thresholds,
        at.config, at.mapping, at.packet, at.recovery, at.cts0, at.cts1>(
        first, second, current, values);
}

// A step count of two means both stores issued, even on final cancellation.
template<uint64_t FirstBytes, uint64_t SecondBytes, Endpoints at>
[[nodiscard]] constexpr operations::Progress quiesce(
    const auto& first, const auto& second, auto&& current,
    uint32_t reset, uint32_t recovery_stop) noexcept {
    const uint32_t values[] = {reset, recovery_stop};
    return operations::write_plan<FirstBytes, SecondBytes, at.control, at.recovery>(
        first, second, current, values);
}

// Enter with the lock held, the packet saved, ownership marked and silence primed.
// link_matches checks both connection and clock. poll_active must bound its wait
// and require an active channel without errors. Cleanup owns all rollback.
[[nodiscard]] constexpr bool start(auto& hooks) noexcept {
    if (hooks.current() && hooks.link_matches() &&
        hooks.current() && hooks.program() &&
        hooks.current() && hooks.verify_packet() &&
        hooks.current() && hooks.link_matches() &&
        hooks.current() && hooks.publish() &&
        hooks.current() && hooks.enable() &&
        hooks.current() && hooks.poll_active() && hooks.current()) {
        hooks.report();
        if (hooks.current()) return true;
    }
    hooks.cleanup();
    return false;
}

} // namespace pectin::audio::stream_transaction
