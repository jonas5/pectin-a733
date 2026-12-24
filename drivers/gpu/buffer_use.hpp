#pragma once

#include <stdint.h>

namespace pectin::v3d {

/* Jobs and copies that still use a buffer, and whether its owner has released it.
 * A buffer released while in use is freed when its last use ends. */
class BufferUse {
public:
    [[nodiscard]] bool pin() noexcept {
        if (users_ == 0xffu) return false;
        ++users_;
        return true;
    }
    /* true: this was the last use of a released buffer, so free it now */
    [[nodiscard]] bool unpin() noexcept {
        if (users_) --users_;
        return released_ && !users_;
    }
    /* true: nothing uses the buffer, so free it now */
    [[nodiscard]] bool release() noexcept {
        released_ = true;
        return !users_;
    }
    bool released() const noexcept { return released_; }
    uint8_t users() const noexcept { return users_; }

private:
    uint8_t users_;
    bool released_;
};

}  // namespace pectin::v3d
