// SPDX-License-Identifier: MIT

#ifndef RECORD_PAIR_HPP
#define RECORD_PAIR_HPP

#include <stddef.h>
#include <stdint.h>

namespace record_pair {

inline constexpr size_t capacity = 256;
using buffer = uint8_t[capacity];

struct acquisition {
    bool success;
    uint64_t length;
};

enum class status { agreement, different_data, unusable };

struct result {
    status state;
    size_t length;
};

namespace detail {

constexpr bool usable(acquisition read) noexcept {
    return read.success && (read.length == 128 || read.length == capacity);
}

inline result reject(status reason, uint8_t* output) noexcept {
    for (size_t i = 0; i < capacity; ++i) {
        output[i] = 0;
    }
    return {reason, 0};
}

} // namespace detail

// Supply capacity writable bytes for output. Each acquire(source, destination)
// must synchronously fill a fresh record and return its actual length or fail.
template<class Acquire>
[[nodiscard]] result compare(const uint32_t source, uint8_t* const output,
                             Acquire&& acquire) noexcept {
    if (output == nullptr) {
        return {status::unusable, 0};
    }

    const acquisition first = acquire(source, output);
    if (!detail::usable(first)) {
        return detail::reject(status::unusable, output);
    }

    buffer other;
    const acquisition second = acquire(source, &other[0]);
    if (!detail::usable(second)) {
        return detail::reject(status::unusable, output);
    }
    if (first.length != second.length) {
        return detail::reject(status::different_data, output);
    }

    const auto length = static_cast<size_t>(first.length);
    bool different = false;
    for (size_t i = 0; i < length; ++i) {
        if (output[i] != other[i]) {
            different = true;
        }
    }
    if (different) {
        return detail::reject(status::different_data, output);
    }
    for (size_t i = length; i < capacity; ++i) {
        output[i] = 0;
    }
    return {status::agreement, length};
}

} // namespace record_pair

#endif
