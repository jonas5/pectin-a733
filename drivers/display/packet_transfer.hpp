// SPDX-License-Identifier: MIT
#pragma once

#include "avi_image.hpp"
#include "hdmi_packets.hpp"
#include "stereo_image.hpp"
#include "word_wait.hpp"

namespace pectin::operations {

struct Avi { bool a0; uint32_t aspect, r, vic; };
struct Audio { uint32_t hz; };
struct Slot { Address at; uint64_t bytes; };

// Keep the validated frame and encoded image unchanged until the transfer completes.
struct TrustedImage {
    const uint32_t (&words)[9];
    explicit constexpr TrustedImage(const avi_image::Image& image) noexcept : words(image.words) {}
    explicit constexpr TrustedImage(const stereo_image::Image& image) noexcept : words(image.words) {}
    TrustedImage(const avi_image::Image&&) = delete;
    TrustedImage(const stereo_image::Image&&) = delete;
};

template<class Inhibit, class Release>
struct Packet {
    Slot slot;
    Inhibit inhibit;
    Match inactive;
    Release release;
    Match active;
};

enum class Phase { invalid, inactive, active, complete };

struct Transfer {
    Phase phase;
    Status status;
    bounded_sample::result inactive, active;
};

constexpr bool fits_slot(uint64_t extent, uint64_t offset, uint64_t capacity) noexcept {
    return fits(extent, offset) && capacity >= 36 &&
           capacity <= extent - offset && offset <= UINT32_MAX - 32;
}

namespace detail {

constexpr bool outside(Slot slot, Address at) noexcept {
    return at.bank != slot.at.bank || at.offset < slot.at.offset ||
           at.offset - slot.at.offset >= slot.bytes;
}

template<class Region, size_t N, class I, class R>
constexpr bool valid_packet(const Bank<Region> (&banks)[N], Packet<I,R> op) noexcept {
    const auto at = op.slot.at;
    const auto check = [&](auto action) noexcept {
        return outside(op.slot, action.at) && valid(banks, action);
    };
    return valid(banks, at) && fits_slot(banks[at.bank].bytes, at.offset, op.slot.bytes) &&
           check(op.inhibit) && check(op.inactive) && check(op.release) && check(op.active);
}

constexpr bounded_sample::result evidence(Sample last) noexcept {
    return {last.sample, last.count, last.status == Status::matched};
}

[[gnu::always_inline]] constexpr Transfer prepared(TrustedImage frame, auto send) noexcept {
    return send(frame.words);
}
constexpr Transfer prepared(Avi input, auto send) noexcept {
    hdmi_packets::AviFrame frame;
    avi_image::Image image;
    if (!hdmi_packets::avi_frame(input.a0, input.aspect, input.r, input.vic, frame) ||
        !avi_image::encode(frame.bytes, image)) return {};
    return send(image.words);
}
constexpr Transfer prepared(Audio input, auto send) noexcept {
    hdmi_packets::AudioFrame frame;
    stereo_image::Image image;
    if (!hdmi_packets::audio_frame(input.hz, frame) ||
        !stereo_image::encode(frame.bytes, image)) return {};
    return send(image.words);
}

template<class T>
concept PacketInput = requires(const T& frame) {
    prepared(frame, [](const uint32_t (&)[9]) noexcept { return Transfer{}; });
};

} // namespace detail

// Keep mappings stable and transmission inhibited through all nine stores.
// A matching status does not guarantee delivery to the sink.
template<class I, class R, class Keep = Continue>
[[nodiscard]] constexpr Transfer upload(const auto& banks, Packet<I,R> op,
                                        const detail::PacketInput auto& input,
                                        Wait before, Wait after, auto&& sleep,
                                        Keep&& keep = {}) noexcept {
    if (!before.attempts || !after.attempts || !valid(before) || !valid(after) ||
        !detail::valid_packet(banks, op)) return {};
    return detail::prepared(input, [&](const uint32_t (&words)[9]) noexcept -> Transfer {
        if (!write(banks, op.inhibit)) return {};
        const auto idle = observe(banks, op.inactive, before, sleep, keep);
        const auto inactive = detail::evidence(idle);
        if (!inactive.matched) return {Phase::inactive, idle.status, inactive, {}};
        const auto at = op.slot.at;
        for (uint32_t i = 0; i < 9; ++i)
            banks[at.bank].region.wr32(static_cast<uint32_t>(at.offset) + 4*i, words[i]);
        if (!write(banks, op.release)) return {Phase::active, Status::invalid, inactive, {}};
        const auto last = observe(banks, op.active, after, sleep, keep);
        const auto active = detail::evidence(last);
        return {active.matched ? Phase::complete : Phase::active, last.status, inactive, active};
    });
}

// Use separate control and packet banks with matching active-high enable and status bits.
struct PacketLayout {
    uint64_t control_bytes, packet_bytes, config, status, byte_offset, slot_bytes;
    uint32_t mask;
};

template<PacketLayout L, class Region, class Keep = Continue>
[[nodiscard, gnu::always_inline]] constexpr Transfer upload(
    const Region& control, const Region& packet, const detail::PacketInput auto& input,
    Wait before, Wait after, auto&& sleep, Keep&& keep = {}) noexcept {
    static_assert(fits(L.control_bytes, L.config) && fits(L.control_bytes, L.status) &&
                  fits_slot(L.packet_bytes, L.byte_offset, L.slot_bytes) && L.mask);
    if (!before.attempts || !after.attempts || !valid(before) || !valid(after) ||
        &control == &packet || !control.valid() || !packet.valid()) return {};

    return detail::prepared(input, [&](const uint32_t (&words)[9])
            __attribute__((always_inline)) noexcept -> Transfer {
        if (!replace_word(control, L.config, L.mask, 0)) return {};
        const auto idle = observe_word(control, L.status, L.mask, 0, before, sleep, keep);
        const auto inactive = detail::evidence(idle);
        if (!inactive.matched) return {Phase::inactive, idle.status, inactive, {}};
        for (uint32_t i = 0; i < 9; ++i)
            packet.wr32(static_cast<uint32_t>(L.byte_offset) + 4*i, words[i]);
        if (!replace_word(control, L.config, L.mask, L.mask))
            return {Phase::active, Status::invalid, inactive, {}};
        const auto last = observe_word(control, L.status, L.mask, L.mask, after, sleep, keep);
        const auto active = detail::evidence(last);
        return {active.matched ? Phase::complete : Phase::active, last.status, inactive, active};
    });
}

} // namespace pectin::operations
