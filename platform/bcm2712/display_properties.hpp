#pragma once

#include "properties.hpp"
#include "property_pair.hpp"

// Firmware overwrites the request in place. Validate the entire reply before publishing it.
namespace pectin::mbox::display_properties {

constexpr bool clock(uint32_t id) noexcept {
    return id == kClkM2mc || id == kClkPixelBvb || id == kClkDisp;
}

template<class Send, unsigned N>
bool checked(Send send, property::Tag<N> &tag) noexcept {
    static_assert(N == 2 || N == 3 || N == 34);
    return property::single([&](uint32_t *words, uint32_t count) {
        constexpr unsigned size = N + 6u;
        if (count != size) return false;
        uint32_t original[size];
        for (unsigned i = 0; i < size; ++i) original[i] = words[i];
        if (!send(words, count)) return false;

        // This fixed encoder has no padding for additional tags. Its decoder
        // reads the first tag, so require that exact position as well.
        if (words[2] != tag.id) return false;
        const auto result = property_pair::check(original, size, words, size, tag.id, tag.data[0], true);
        using property_pair::outcome;
        if constexpr (N == 34) return result.status == outcome::edid_ok;
        if (tag.id == property_pair::set_clock_state) return result.status == outcome::exact;
        if (tag.id == property_pair::set_clock_rate)
            return result.status == outcome::exact || result.status == outcome::adjusted;
        return (tag.id == property_pair::get_max_rate || tag.id == property_pair::get_clock_rate) &&
               result.status == outcome::rate;
    }, tag);
}

template<class Send>
bool read_rate(Send send, uint32_t property_id, uint32_t id, uint32_t *hz) noexcept {
    property::Tag<2> tag(property_id, id);
    if (!checked(send, tag)) return false;
    if (hz) *hz = tag.data[1];
    return true;
}

template<class Send>
bool maximum(Send send, uint32_t id, uint32_t *hz) noexcept {
    return read_rate(send, property_pair::get_max_rate, id, hz);
}

template<class Send>
bool configured(Send send, uint32_t id, uint32_t *hz) noexcept {
    return read_rate(send, property_pair::get_clock_rate, id, hz);
}

template<class Send>
bool set_rate(Send send, uint32_t id, uint32_t hz, uint32_t skip_turbo, uint32_t *actual) noexcept {
    property::Tag<3> tag(property_pair::set_clock_rate, id, hz, skip_turbo);
    if (!checked(send, tag)) return false;
    if (actual) *actual = tag.data[1];
    return true;
}

template<class Send>
bool set_state(Send send, uint32_t id, uint32_t state) noexcept {
    property::Tag<2> tag(property_pair::set_clock_state, id, state);
    return checked(send, tag);
}

template<class Send>
bool edid(Send send, uint32_t index, uint8_t *block) noexcept {
    if (!block) return false;
    property::Tag<34> tag(property_pair::get_edid_block, index);
    if (!checked(send, tag)) return false;
    const auto *bytes = reinterpret_cast<const uint8_t *>(tag.data + 2);
    for (unsigned i = 0; i < 128; ++i) block[i] = bytes[i];
    return true;
}

} // namespace pectin::mbox::display_properties
