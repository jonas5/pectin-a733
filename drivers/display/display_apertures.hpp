// SPDX-License-Identifier: MIT
#pragma once

#include <stddef.h>
#include "bcm2712_resources.hpp"

namespace pectin {

enum class DisplaySilicon { unknown, unsupported, bcm2712 };

template<class Region>
struct DisplayShared {
    Region hvs, hd, dvp_controller;
};

template<class Region>
struct DisplayPort {
    Region pixelvalve, hdmi, dvp, phy, rm, packet, csc;
};

// Serialize all operations. Each Region owns its exact byte interval until
// destruction, remains empty on map failure, and outlives every borrowed view.
template<class Region>
class DisplayApertures {
public:
    DisplayApertures() = default;
    DisplayApertures(const DisplayApertures&) = delete;
    DisplayApertures& operator=(const DisplayApertures&) = delete;

    // The platform may map shared().hvs alone for identification.
    DisplayShared<Region>& shared() noexcept { return shared_; }
    // Requires ready(port).
    DisplayPort<Region>& local(size_t port) noexcept { return ports_[port]; }

    [[nodiscard]] bool ready(size_t port) const noexcept {
        return port < 2 && ready_[port];
    }

    [[nodiscard]] bool acquire_shared(DisplaySilicon silicon) noexcept {
        namespace r = bcm2712_resources;
        return silicon == DisplaySilicon::bcm2712 && ensure(shared_.hvs, r::hvs)
            && ensure(shared_.hd, r::hd) && ensure(shared_.dvp_controller, r::dvp_controller);
    }

    [[nodiscard]] bool acquire(DisplaySilicon silicon, size_t port) noexcept {
        if (port >= 2 || !acquire_shared(silicon))
            return false;

        namespace r = bcm2712_resources;
        auto& v = ports_[port];
        const auto& h = port == 0 ? r::hdmi0 : r::hdmi1;
        ready_[port] = ensure(v.pixelvalve, port == 0 ? r::pixelvalve0 : r::pixelvalve1)
            && ensure(v.hdmi, h.hdmi) && ensure(v.dvp, h.dvp) && ensure(v.phy, h.phy)
            && ensure(v.rm, h.rm) && ensure(v.packet, h.packet) && ensure(v.csc, h.csc);
        return ready_[port];
    }

private:
    static bool ensure(Region& region, bcm2712_resources::Interval interval) noexcept {
        // A reported success with an empty region must remain retryable.
        return region.valid() || (region.map(interval.base, interval.size) && region.valid());
    }

    DisplayShared<Region> shared_{};
    DisplayPort<Region> ports_[2]{};
    bool ready_[2]{};
};

} // namespace pectin
