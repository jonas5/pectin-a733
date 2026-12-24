// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace pectin::sink_caps {

enum class diagnostic : uint8_t {
    ok,
    null_input,
    wrong_size,
    not_cta,
    unsupported_revision,
    unsupported_offset,
    block_overrun,
    short_vendor_id,
    short_legacy,
    short_forum,
    unsupported_forum_version,
    duplicate_legacy,
    duplicate_forum
};

enum class vendor_kind : uint8_t { unidentified, other, legacy, forum };

struct raw_byte {
    bool present{};
    uint8_t value{};
};

struct vendor_block {
    diagnostic status;
    vendor_kind kind{vendor_kind::unidentified};
    raw_byte identifier[3]{};
    raw_byte legacy_address[2]{};
    raw_byte legacy_max_clock{};
    raw_byte forum_version{};
    raw_byte forum_max_rate{};
    raw_byte forum_flags{};
};

// The caller checks tag 3 and supplies exactly the N bytes after the header.
// Present bytes remain inspectable on format errors. Check status before use.
[[nodiscard]] constexpr vendor_block inspect_vendor(const uint8_t* payload, size_t n) noexcept {
    if (!payload) return {diagnostic::null_input};
    if (n > 31) return {diagnostic::wrong_size};

    // Offsets are relative to the block header, so payload[0] is byte 1.
    const auto byte = [payload, n](size_t offset) noexcept {
        return offset <= n ? raw_byte{true, payload[offset - 1]} : raw_byte{};
    };

    vendor_block out{diagnostic::ok};
    out.identifier[0] = byte(1);
    out.identifier[1] = byte(2);
    out.identifier[2] = byte(3);
    if (n < 3) {
        out.status = diagnostic::short_vendor_id;
    } else if (payload[0] == 0x03 && payload[1] == 0x0c && payload[2] == 0x00) {
        out.kind = vendor_kind::legacy;
        out.legacy_address[0] = byte(4);
        out.legacy_address[1] = byte(5);
        out.legacy_max_clock = byte(7);
        if (n < 5) out.status = diagnostic::short_legacy;
    } else if (payload[0] == 0xd8 && payload[1] == 0x5d && payload[2] == 0xc4) {
        out.kind = vendor_kind::forum;
        out.forum_version = byte(4);
        out.forum_max_rate = byte(5);
        out.forum_flags = byte(6);
        if (n < 7) out.status = diagnostic::short_forum;
        else if (out.forum_version.value != 1) out.status = diagnostic::unsupported_forum_version;
    } else {
        out.kind = vendor_kind::other;
    }
    return out;
}

enum class legacy_clock : uint8_t { no_block, omitted, zero, positive };
enum class forum_rate : uint8_t { no_block, zero, positive_up_to_340, above_340 };

struct legacy_vsdb {
    bool present{};  // HDMI indicator when parsing the first CTA extension
    bool has_clock_field{};
    uint8_t max_clock_raw{};

    constexpr legacy_clock clock() const noexcept {
        if (!present) return legacy_clock::no_block;
        if (!has_clock_field) return legacy_clock::omitted;
        return max_clock_raw == 0 ? legacy_clock::zero : legacy_clock::positive;
    }

    // Only a positive field supplies an explicit ceiling.
    constexpr unsigned max_clock_mhz() const noexcept {
        return 5u * max_clock_raw;
    }
};

struct forum_vsdb {
    bool present{};
    bool scdc_present{};  // Meaningful only when this block is present
    uint8_t max_rate_raw{};

    constexpr forum_rate rate() const noexcept {
        if (!present) return forum_rate::no_block;
        if (max_rate_raw == 0) return forum_rate::zero;
        return max_rate_raw > 68 ? forum_rate::above_340 : forum_rate::positive_up_to_340;
    }

    // Millions of TMDS characters per second per channel.
    constexpr unsigned max_rate_mchars_per_second_per_channel() const noexcept {
        return 5u * max_rate_raw;
    }
};

struct result {
    diagnostic status;
    legacy_vsdb legacy{};
    forum_vsdb forum{};

    constexpr bool ok() const noexcept { return status == diagnostic::ok; }
};

// The caller verifies the extension checksum before parsing.
[[nodiscard]] constexpr result parse(const uint8_t* bytes, size_t size) noexcept {
    if (!bytes) return {diagnostic::null_input};
    if (size != 128) return {diagnostic::wrong_size};
    if (bytes[0] != 0x02) return {diagnostic::not_cta};
    if (bytes[1] != 3) return {diagnostic::unsupported_revision};

    const size_t end = bytes[2];
    if (end < 4 || end > 127) return {diagnostic::unsupported_offset};

    result out{diagnostic::ok};
    for (size_t pos = 4; pos < end;) {
        const uint8_t* block = bytes + pos;
        const size_t n = block[0] & 0x1fu;
        if (n + 1 > end - pos) return {diagnostic::block_overrun};
        pos += n + 1;

        if ((block[0] >> 5) != 3) continue;
        const auto vendor = inspect_vendor(block + 1, n);
        if (vendor.status != diagnostic::ok) return {vendor.status};

        if (vendor.kind == vendor_kind::legacy) {
            if (out.legacy.present) return {diagnostic::duplicate_legacy};
            out.legacy.present = true;
            out.legacy.has_clock_field = vendor.legacy_max_clock.present;
            out.legacy.max_clock_raw = vendor.legacy_max_clock.value;
        } else if (vendor.kind == vendor_kind::forum) {
            if (out.forum.present) return {diagnostic::duplicate_forum};
            out.forum.present = true;
            out.forum.max_rate_raw = vendor.forum_max_rate.value;
            out.forum.scdc_present = (vendor.forum_flags.value & 0x80u) != 0;
        }
    }
    return out;
}

} // namespace pectin::sink_caps
