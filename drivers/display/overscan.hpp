#pragma once
#include <stdint.h>

namespace pectin::display::overscan {

// CTA-861 video capability values. IOAVVideoScanInformation uses the same ones.
enum class Scan : uint8_t { none, overscan, underscan, selectable };

// What a monitor does with the edges of a picture. macOS offers its Underscan
// slider while the current timing is marked as overscanned. This follows
// IOAVFamily in 26B131, so the slider appears for the same monitors as on a Mac.
struct Sink {
    Scan preferred, computer, television;

    constexpr Scan timing(bool is_preferred, uint8_t vic) const noexcept {
        if (is_preferred && preferred != Scan::none) return preferred;
        return vic > 1 ? television : computer;
    }
};

// A monitor without a CTA extension shows the whole picture.
inline constexpr Sink plain{Scan::none, Scan::underscan, Scan::underscan};

// The caller verifies the tag and checksum of the 128-byte CTA extension.
constexpr Sink read(const uint8_t *cta) noexcept {
    Sink sink{Scan::none, Scan::overscan, Scan::overscan};
    if (cta[1] < 2) return sink;
    const unsigned end = cta[2] <= 127 ? cta[2] : 0;
    for (unsigned at = 4; cta[1] >= 3 && at < end;) {
        const unsigned size = cta[at] & 31;
        if (at + size >= end) break;
        // Extended tag 0 is the video capability data block.
        if (cta[at] >> 5 == 7 && size >= 2 && cta[at + 1] == 0) {
            const auto field = [bits = cta[at + 2]](unsigned shift) { return Scan(bits >> shift & 3); };
            sink = {field(4), field(2), field(0)};
        }
        at += size + 1;
    }
    if (cta[3] & 0x80) sink.computer = Scan::underscan;
    return sink;
}

} // namespace pectin::display::overscan
