// SPDX-License-Identifier: MIT
#ifndef PECTIN_RESTORATION_RECORD_LOAN_HPP
#define PECTIN_RESTORATION_RECORD_LOAN_HPP

#include <stddef.h>
#include <stdint.h>

namespace pectin::restoration {

// The caller serializes access and confirms every external change. A match
// describes the expected record but grants no permission to modify it.
template <size_t N>
class RecordLoan {
    static_assert(N > 0, "A record must contain at least one word");
    using Record = uint32_t[N];

    enum class State : unsigned char { clear, missing, complete };
    State state_ = State::clear;
    bool original_enabled_ = false;
    bool expected_enabled_ = false;
    uint32_t token_ = 0;
    Record original_{};
    Record expected_{};

    constexpr bool complete_for(uint32_t token) const noexcept {
        return state_ == State::complete && token == token_;
    }

    static constexpr bool equal(const Record& a, const Record& b) noexcept {
        for (size_t i = 0; i < N; ++i) {
            if (a[i] != b[i]) {
                return false;
            }
        }
        return true;
    }

public:
    constexpr bool pending() const noexcept {
        return state_ != State::clear;
    }

    // The record is already suspended. Preserve its flag from before suspension.
    constexpr bool capture(uint32_t token, const Record& original, bool enabled) noexcept {
        if (pending()) {
            return false;
        }
        token_ = token;
        original_enabled_ = enabled;
        expected_enabled_ = false;
        for (size_t i = 0; i < N; ++i) {
            original_[i] = original[i];
            expected_[i] = original[i];
        }
        state_ = State::complete;
        return true;
    }

    constexpr bool note_missing(uint32_t token) noexcept {
        if (pending()) {
            return false;
        }
        token_ = token;
        state_ = State::missing;
        return true;
    }

    constexpr bool matches(uint32_t token, const Record& observed, bool enabled) const noexcept {
        return complete_for(token) && enabled == expected_enabled_ && equal(observed, expected_);
    }

    constexpr bool original_enabled(uint32_t token) const noexcept {
        return complete_for(token) && original_enabled_;
    }

    constexpr bool saved(uint32_t token, Record& out) const noexcept {
        if (!complete_for(token)) {
            return false;
        }
        for (size_t i = 0; i < N; ++i) {
            out[i] = original_[i];
        }
        return true;
    }

    constexpr bool report_word(uint32_t token, size_t index, uint32_t value) noexcept {
        if (!complete_for(token) || expected_enabled_ || index >= N) {
            return false;
        }
        expected_[index] = value;
        return true;
    }

    constexpr bool report_enabled(uint32_t token, bool value) noexcept {
        if (!complete_for(token)) {
            return false;
        }
        expected_enabled_ = value;
        return true;
    }

    constexpr bool finish(uint32_t token, const Record& observed, bool enabled) noexcept {
        if (!matches(token, observed, enabled) || enabled != original_enabled_ ||
            !equal(observed, original_)) {
            return false;
        }
        state_ = State::clear;
        return true;
    }

    constexpr bool finish_missing(uint32_t token, bool independently_enabled) noexcept {
        if (state_ != State::missing || token != token_ || !independently_enabled) {
            return false;
        }
        state_ = State::clear;
        return true;
    }

    constexpr bool retire_if_changed(uint32_t current_token) noexcept {
        if (!pending() || current_token == token_) {
            return false;
        }
        state_ = State::clear;
        return true;
    }
};

} // namespace pectin::restoration

#endif
