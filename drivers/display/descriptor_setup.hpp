// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace pectin::descriptor_setup {

struct Control {
    uint32_t offset, mask, value;
};

struct Write {
    uint32_t offset, value;
};

template<size_t N>
struct Configuration {
    uint32_t region_bytes;
    Control control;
    Write writes[N];
};

enum class Status {
    ok, invalid, incompatible, recovery_required, read_failed, control_failed,
    setup_failed, store_failed, fence_failed, select_failed
};

namespace detail {

template<class T>
inline constexpr bool is_void = false;
template<>
inline constexpr bool is_void<void> = true;

constexpr bool fits(uint32_t offset, uint32_t bytes) noexcept {
    return offset % 4 == 0 && offset <= bytes && bytes - offset >= 4;
}

template<size_t N>
constexpr bool valid(const Configuration<N>& c) noexcept {
    if (!c.control.mask || !fits(c.control.offset, c.region_bytes))
        return false;
    for (auto write : c.writes)
        if (!fits(write.offset, c.region_bytes))
            return false;
    return true;
}

} // namespace detail

// One instance per hardware lifetime. The owner serializes all operations,
// prevents reentry, and supplies constant configuration objects with static lifetime.
template<size_t N>
class Setup {
    // Identical configurations share a tag so runtime checks need only compare identities.
    template<Configuration<N>>
    inline static constexpr uint8_t tag_{};
    inline static constexpr uint8_t blocked_{};
    const uint8_t* live_{};

public:
    constexpr Setup() noexcept = default;
    Setup(const Setup&) = delete;
    Setup& operator=(const Setup&) = delete;

    [[nodiscard]] constexpr bool ready() const noexcept { return live_ && live_ != &blocked_; }

    // Invalidate only after a reset or recovery of the entire shared device.
    constexpr void invalidate() noexcept { live_ = nullptr; }

    template<const Configuration<N>& C>
    [[nodiscard]] constexpr Status apply_checked(auto&& read, auto&& write) noexcept {
        static_assert(detail::valid(C));
        if (live_) {
            if (live_ == &blocked_)
                return Status::recovery_required;
            return live_ == &tag_<C> ? Status::ok : Status::incompatible;
        }

        const auto control = C.control;
        uint32_t current;
        if (!read(control.offset, current))
            return Status::read_failed;
        live_ = &blocked_;
        if (!(current & control.mask) && !write(control.offset, control.value))
            return Status::control_failed;
        for (auto w : C.writes)
            if (!write(w.offset, w.value))
                return Status::setup_failed;
        live_ = &tag_<C>;
        return Status::ok;
    }

    // For regions whose accesses cannot report failure once valid.
    template<const Configuration<N>& C>
    [[nodiscard]] constexpr bool apply(auto& region) noexcept {
        return region.valid() && apply_checked<C>(
            [&](uint32_t offset, uint32_t& v) noexcept {
                v = region.rd32(offset);
                return true;
            },
            [&](uint32_t offset, uint32_t v) noexcept {
                static_assert(detail::is_void<decltype(region.wr32(offset, v))>);
                region.wr32(offset, v);
                return true;
            }) == Status::ok;
    }
};

struct Target {
    uint32_t port, region_bytes;
    uint32_t base_bytes, capacity_words;
    uint32_t selected_word; // Relative to base_bytes, already normalized by the owner.
    uint32_t head_offset;   // Byte offset in the same region, bound to port by the owner.
};

// Check remaining words before scaling offsets to bytes.
[[nodiscard]] constexpr bool valid(Target t, size_t count) noexcept {
    if (t.port >= 2 || !detail::fits(t.head_offset, t.region_bytes) ||
        !detail::fits(t.base_bytes, t.region_bytes) ||
        t.capacity_words > (t.region_bytes - t.base_bytes) / 4 ||
        t.selected_word >= t.capacity_words || !count || count > t.capacity_words - t.selected_word)
        return false;
    const uint32_t start = t.base_bytes + 4 * t.selected_word;
    return t.head_offset < start || t.head_offset - start >= count * 4;
}

// The owner provides stable source words, an inactive range disjoint from
// all live storage, and the platform's visibility fence. No rollback occurs.
// select_failed means the words are published but activation is uncertain.
template<size_t N>
[[nodiscard]] constexpr Status publish_checked(Target t, const uint32_t (&words)[N],
                                                auto&& write, auto&& fence) noexcept {
    if (!valid(t, N))
        return Status::invalid;
    uint32_t offset = t.base_bytes + 4 * t.selected_word;
    for (auto word : words) {
        if (!write(offset, word))
            return Status::store_failed;
        offset += 4;
    }
    if (!fence())
        return Status::fence_failed;
    return write(t.head_offset, t.selected_word) ? Status::ok : Status::select_failed;
}

// Cursor updates need a copy of the active descriptor prefix.
template<size_t N, size_t K>
[[nodiscard]] constexpr Status publish(auto& region, Target t, const uint32_t (&words)[N],
                                        uint32_t (&prefix)[K], auto&& fence) noexcept {
    static_assert(K <= N);
    static_assert(detail::is_void<decltype(fence())>);
    if (!region.valid())
        return Status::invalid;
    const auto status = publish_checked(t, words,
        [&](uint32_t offset, uint32_t value) noexcept {
            static_assert(detail::is_void<decltype(region.wr32(offset, value))>);
            region.wr32(offset, value);
            return true;
        },
        [&]() noexcept { fence(); return true; });
    if (status == Status::ok)
        for (size_t i = 0; i < K; ++i)
            prefix[i] = words[i];
    return status;
}

} // namespace pectin::descriptor_setup
