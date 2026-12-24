// SPDX-License-Identifier: MIT
#pragma once

// Include after the platform IOLock declarations. Both native driver units
// use the same published lock, including the first concurrent callers.
#include "lifetime_mutex.hpp"

namespace pectin::hdmi_access {

struct LockOps {
    using Handle = IOLock;
    static Handle *create() noexcept { return kpi_IOLockAlloc(); }
    static void discard(Handle *value) noexcept { kpi_IOLockFree(value); }
    static void enter(Handle *value) noexcept { kpi_IOLockLock(value); }
    static void leave(Handle *value) noexcept { kpi_IOLockUnlock(value); }
};

using Mutex = lifetime::Mutex<LockOps>;
inline constinit Mutex shared;

class [[nodiscard]] Guard {
    Mutex::Guard acquired_{shared};
public:
    explicit operator bool() const noexcept { return static_cast<bool>(acquired_); }
};

} // namespace pectin::hdmi_access
