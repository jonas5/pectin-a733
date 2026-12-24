// SPDX-License-Identifier: MIT
#ifndef LIFETIME_MUTEX_HPP
#define LIFETIME_MUTEX_HPP

namespace lifetime {

// Ops provides thread-safe, noexcept callbacks. A published handle stays live
// forever. Use from ordinary threads only, without recursive acquisition.
template<class Ops>
class Mutex {
    using Handle = typename Ops::Handle;
    static_assert(__atomic_always_lock_free(sizeof(Handle*), nullptr),
                  "Mutex requires lock-free pointer atomics");

    Handle* handle_ = nullptr;

    Handle* get_or_create() noexcept {
        if (Handle* ready = __atomic_load_n(&handle_, __ATOMIC_ACQUIRE))
            return ready;

        Handle* candidate = Ops::create();
        if (!candidate)
            return __atomic_load_n(&handle_, __ATOMIC_ACQUIRE);

        // A strong exchange can only fail if another creator published.
        // Acquire on failure makes the winner's initialization visible too.
        Handle* winner = nullptr;
        if (__atomic_compare_exchange_n(&handle_, &winner, candidate, false,
                                        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            return candidate;

        Ops::discard(candidate);
        return winner;
    }

public:
    constexpr Mutex() noexcept = default;
    Mutex(const Mutex&) = delete;
    Mutex& operator=(const Mutex&) = delete;
    Mutex(Mutex&&) = delete;
    Mutex& operator=(Mutex&&) = delete;

    // Check acquisition before touching protected state. Destroy on the
    // acquiring thread. An empty guard never acquires or releases a lock.
    class [[nodiscard]] Guard {
        Handle* const acquired_;

    public:
        explicit Guard(Mutex& slot) noexcept : acquired_(slot.get_or_create()) {
            if (acquired_)
                Ops::enter(acquired_);
        }

        ~Guard() noexcept {
            if (acquired_)
                Ops::leave(acquired_);
        }

        explicit operator bool() const noexcept { return acquired_ != nullptr; }

        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;
        Guard(Guard&&) = delete;
        Guard& operator=(Guard&&) = delete;
    };
};

} // namespace lifetime
#endif
