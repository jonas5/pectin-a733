// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "level_cycle.hpp"

namespace pectin::static_program {

enum class Bank : uint8_t { a, b };
enum class Tag : uint8_t { write = 1, payload, block, pulse, sleep_ms };

struct Limits {
    size_t a_bytes, b_bytes, payload_count;
    uint64_t max_total_us;
};

// Keep block length coupled to its source array.
class Words {
    const uint32_t* data_ = nullptr;
    size_t count_ = 0;
public:
    constexpr Words() = default;
    template<size_t N>
    constexpr explicit Words(const uint32_t (&words)[N]) : data_(words), count_(N) {}
    constexpr size_t size() const noexcept { return count_; }
    constexpr uint32_t operator[](size_t i) const noexcept { return data_[i]; }
};

struct Op {
    Tag tag;
    Bank bank;
    uint64_t offset;
    uint64_t argument = 0; // Fixed word, payload index or bit number.
    uint64_t duration = 0; // Microseconds for pulse, milliseconds for sleep_ms.
    ActiveLevel active = ActiveLevel::low;
    Words words{};
};

constexpr Op write(Bank bank, uint64_t offset, uint64_t value) noexcept {
    return {Tag::write, bank, offset, value};
}

constexpr Op payload(Bank bank, uint64_t offset, uint64_t index) noexcept {
    return {Tag::payload, bank, offset, index};
}

template<size_t N>
constexpr Op block(Bank bank, uint64_t offset, const uint32_t (&words)[N]) noexcept {
    return {.tag = Tag::block, .bank = bank, .offset = offset, .words = Words(words)};
}

constexpr Op pulse(Bank bank, uint64_t offset, uint64_t bit, ActiveLevel active,
                   uint64_t hold_us) noexcept {
    return {Tag::pulse, bank, offset, bit, hold_us, active};
}

constexpr Op sleep_ms(uint64_t ms) noexcept {
    return {Tag::sleep_ms, Bank::a, 0, 0, ms};
}

namespace detail {

constexpr bool valid_length(size_t bytes) noexcept {
    return bytes >= 4 && bytes % 4 == 0 && bytes - 4 <= UINT32_MAX;
}

} // namespace detail

template<size_t N>
[[nodiscard]] constexpr bool valid(Limits limits, const Op (&ops)[N]) noexcept {
    if (!detail::valid_length(limits.a_bytes) || !detail::valid_length(limits.b_bytes))
        return false;
    auto remaining = limits.max_total_us;
    for (const auto& op : ops) {
        if (op.bank != Bank::a && op.bank != Bank::b) return false;
        const auto bytes = op.bank == Bank::a ? limits.a_bytes : limits.b_bytes;
        if (op.offset % 4 || op.offset > bytes - 4) return false;
        uint64_t us = 0;
        switch (op.tag) {
        case Tag::write:
            if (op.argument > UINT32_MAX) return false;
            break;
        case Tag::payload:
            if (op.argument >= limits.payload_count) return false;
            break;
        case Tag::block:
            if (!op.words.size() || op.words.size() > (bytes - op.offset) / 4) return false;
            // Force each source word to be readable in constant evaluation.
            for (size_t i = 0; i < op.words.size(); ++i) (void)op.words[i];
            break;
        case Tag::pulse:
            if (op.argument >= 32 || !op.duration || op.duration > UINT32_MAX ||
                (op.active != ActiveLevel::low && op.active != ActiveLevel::high)) return false;
            us = op.duration;
            break;
        case Tag::sleep_ms:
            if (!op.duration || op.duration > UINT32_MAX) return false;
            us = op.duration * 1000;
            break;
        default:
            return false;
        }
        if (us > remaining) return false;
        remaining -= us;
    }
    return true;
}

namespace detail {

template<Bank B>
constexpr const auto& region(const auto& a, const auto& b) noexcept {
    if constexpr (B == Bank::a) return a;
    else return b;
}

// Split at compile time to keep template depth logarithmic. Short-circuit
// evaluation preserves the original ordering and stops at a failed pulse.
template<auto& Ops, size_t Start, size_t Count>
constexpr bool execute(const auto& a, const auto& b, const uint32_t* values,
                       auto& delay_us, auto& delay_ms) noexcept {
    if constexpr (Count > 1) {
        constexpr size_t half = Count / 2;
        return execute<Ops, Start, half>(a, b, values, delay_us, delay_ms) &&
               execute<Ops, Start + half, Count - half>(a, b, values, delay_us, delay_ms);
    } else {
        constexpr auto op = Ops[Start];
        if constexpr (op.tag == Tag::sleep_ms) {
            delay_ms(static_cast<uint32_t>(op.duration));
        } else {
            const auto& r = region<op.bank>(a, b);
            constexpr auto offset = static_cast<uint32_t>(op.offset);
            if constexpr (op.tag == Tag::write) {
                r.wr32(offset, static_cast<uint32_t>(op.argument));
            } else if constexpr (op.tag == Tag::payload) {
                r.wr32(offset, values[op.argument]);
            } else if constexpr (op.tag == Tag::block) {
                for (size_t i = 0; i < op.words.size(); ++i)
                    r.wr32(static_cast<uint32_t>(offset + 4 * i), op.words[i]);
            } else {
                static_assert(op.tag == Tag::pulse);
                return level_cycle(r, offset, static_cast<uint32_t>(op.argument), op.active,
                                   static_cast<uint32_t>(op.duration), delay_us);
            }
        }
        return true;
    }
}

} // namespace detail

// Both mappings must stay valid and exclusively owned throughout execution.
// The caller supplies ordered region operations and synchronous delays.
template<Limits L, auto& Ops, size_t N>
[[nodiscard]] constexpr bool run(const auto& a, const auto& b, const uint32_t (&values)[N],
                                 auto&& delay_us, auto&& delay_ms) noexcept {
    static_assert(N == L.payload_count);
    static_assert(valid(L, Ops));
    return detail::execute<Ops, 0, sizeof(Ops) / sizeof(Op)>(a, b, values, delay_us, delay_ms);
}

template<Limits L, auto& Ops>
[[nodiscard]] constexpr bool run(const auto& a, const auto& b,
                                 auto&& delay_us, auto&& delay_ms) noexcept {
    static_assert(!L.payload_count);
    static_assert(valid(L, Ops));
    return detail::execute<Ops, 0, sizeof(Ops) / sizeof(Op)>(a, b, nullptr, delay_us, delay_ms);
}

} // namespace pectin::static_program
