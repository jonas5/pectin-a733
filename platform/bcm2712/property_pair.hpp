// SPDX-License-Identifier: MIT
#ifndef PROPERTY_PAIR_HPP
#define PROPERTY_PAIR_HPP

#include <stddef.h>
#include <stdint.h>

namespace property_pair {

static_assert(sizeof(uint32_t) == 4);

inline constexpr uint32_t get_clock_state = 0x30001;
inline constexpr uint32_t get_clock_rate = 0x30002;
inline constexpr uint32_t get_measured_rate = 0x30047;
inline constexpr uint32_t get_max_rate = 0x30004;
inline constexpr uint32_t get_min_rate = 0x30007;
inline constexpr uint32_t set_clock_state = 0x38001;
inline constexpr uint32_t set_clock_rate = 0x38002;
inline constexpr uint32_t get_edid_block = 0x30020;

enum class outcome {
    malformed, transport_failed,
    absent, on, off, rate, zero_rate, exact, adjusted,
    edid_ok, edid_stop
};

struct result {
    outcome status = outcome::malformed;
    bool truncated = false;           // Desired length exceeds target capacity.
    uint32_t requested = 0;           // Raw state or rate from a setter.
    uint32_t returned = 0;            // Raw state, rate or EDID status.
    uint32_t skip_turbo = 0;          // Raw third word from a rate setter.
    const uint32_t* edid = nullptr;   // Borrows 32 reply words only on edid_ok.
};

namespace detail {

constexpr uint32_t request_bytes(uint32_t tag) noexcept {
    switch (tag) {
    case get_clock_state:
    case get_clock_rate:
    case get_measured_rate:
    case get_max_rate:
    case get_min_rate:
    case get_edid_block:
        return 4;
    case set_clock_state:
        return 8;
    case set_clock_rate:
        return 12;
    default:
        return 0;
    }
}

struct target {
    const uint32_t* data = nullptr;
    uint32_t capacity = 0;
    uint32_t length = 0;
};

// A target is usable only after finding the end word and checking every tag.
constexpr target scan(const uint32_t* frame, size_t count, uint32_t expected,
                      bool reply) noexcept {
    target found{};
    size_t cursor = 2;
    while (cursor < count) {
        const uint32_t tag = frame[cursor++];
        if (tag == 0) return found;
        if (count - cursor < 2) return {};
        const uint32_t capacity = frame[cursor++];
        const uint32_t flags = frame[cursor++];
        const uint32_t words = capacity / 4 + (capacity % 4 != 0);
        if (words > count - cursor) return {};

        if (tag == expected) {
            if (found.data || (flags >> 31) != reply) return {};
            found = {frame + cursor, capacity, flags & 0x7fffffffu};
        } else if (!reply) {
            return {};
        }
        cursor += words;
    }
    return {};
}

} // namespace detail

// Pass aligned host-endian buffers with their actual word counts.
// The EDID payload borrows storage from the reply.
[[nodiscard]] constexpr result check(const uint32_t* request, size_t request_words,
                                     const uint32_t* reply, size_t reply_words,
                                     uint32_t tag, uint32_t id,
                                     bool transport_ok) noexcept {
    if (!transport_ok) return {outcome::transport_failed};
    const uint32_t sent = detail::request_bytes(tag);
    if (!sent || (tag != get_edid_block && !id)) return {};

    // Equal byte sizes imply equal word counts. Check both before either read.
    if (!request || !reply || request_words != reply_words ||
        request_words < 3 || request_words > UINT32_MAX / 4u) return {};
    if (request[0] != request_words * 4u || reply[0] != request[0] ||
        request[1] != 0 || reply[1] != 0x80000000u) return {};

    const auto in = detail::scan(request, request_words, tag, false);
    const auto out = detail::scan(reply, reply_words, tag, true);
    const uint32_t needed = tag == get_edid_block ? 136u : 8u;
    if (!in.data || !out.data || in.capacity != out.capacity ||
        in.capacity < sent || out.capacity < needed || out.length < needed ||
        in.data[0] != id || out.data[0] != id) return {};

    result r{};
    r.truncated = out.length > out.capacity;
    r.returned = out.data[1];
    if (tag == get_edid_block) {
        r.status = r.returned ? outcome::edid_stop : outcome::edid_ok;
        if (!r.returned) r.edid = out.data + 2;
    } else if (tag == get_clock_state || tag == set_clock_state) {
        if (tag == set_clock_state) r.requested = in.data[1];
        if (r.returned & 2u) {
            r.status = outcome::absent;
        } else if (tag == set_clock_state) {
            r.status = ((r.requested ^ r.returned) & 1u) ? outcome::adjusted : outcome::exact;
        } else {
            r.status = (r.returned & 1u) ? outcome::on : outcome::off;
        }
    } else {
        r.status = r.returned ? outcome::rate : outcome::zero_rate;
        if (tag == set_clock_rate) {
            r.requested = in.data[1];
            r.skip_turbo = in.data[2];
            if (r.returned)
                r.status = r.requested == r.returned ? outcome::exact : outcome::adjusted;
        }
    }
    return r;
}

} // namespace property_pair

#endif
