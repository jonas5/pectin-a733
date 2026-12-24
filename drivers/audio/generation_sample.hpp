// SPDX-License-Identifier: MIT
#ifndef PECTIN_GENERATION_SAMPLE_HPP
#define PECTIN_GENERATION_SAMPLE_HPP

#include <stddef.h>
#include <stdint.h>

namespace pectin::generation_sample {

template<class Read, class Accept>
struct observation {
    Read read;
    Accept accept;
};

// Borrow named callables and store temporaries by value.
template<class Read, class Accept>
observation(Read&&, Accept&&) -> observation<Read, Accept>;

namespace detail {

template<class>
inline constexpr bool is_word = false;
template<>
inline constexpr bool is_word<uint32_t> = true;

template<class Read>
constexpr uint32_t sample(Read& read) noexcept {
    static_assert(noexcept(read()) && is_word<decltype(read())>);
    return read();
}

template<class Predicate>
constexpr bool test(Predicate& predicate, const uint32_t input) noexcept {
    static_assert(noexcept(static_cast<bool>(predicate(input))));
    return static_cast<bool>(predicate(input));
}

// Stop at the first failed guard so later reads cannot touch a disconnected sink.
template<class Current, class Action, class... Items>
constexpr bool visit(uint32_t generation, Current& current, Action action, Items&... items) noexcept {
    return ((detail::test(current, generation) && action(items)) && ...)
        && detail::test(current, generation);
}

} // namespace detail

template<class Current, class... Items>
    requires (sizeof...(Items) > 0)
[[nodiscard]] constexpr bool observe(uint32_t generation, Current&& current, Items&&... items) noexcept {
    return detail::visit(generation, current, [](auto& item) noexcept {
        return detail::test(item.accept, detail::sample(item.read));
    }, items...);
}

template<size_t N, class Current, class... Reads>
    requires (N > 0 && sizeof...(Reads) == N)
[[nodiscard]] constexpr bool collect(uint32_t generation, Current&& current,
                                     uint32_t (&out)[N], Reads&&... reads) noexcept {
    uint32_t staged[N];
    size_t next = 0;
    const bool success = detail::visit(generation, current, [&](auto& read) noexcept {
        staged[next++] = detail::sample(read);
        return true;
    }, reads...);
    if (!success) return false;

    for (size_t i = 0; i < N; ++i) out[i] = staged[i];
    return true;
}

} // namespace pectin::generation_sample

#endif
