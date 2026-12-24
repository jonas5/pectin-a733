#pragma once
#include <stdint.h>

namespace pectin::spi {
// DW APB SSI. A GPIO chip select stays asserted across FIFO gaps.
constexpr uint32_t divisor(uint32_t source, uint32_t limit) {
    if (!limit || !source) return 0;
    const auto n = ((source - 1) / limit + 2u) & ~1u;
    return n <= 65534 ? n : 0;
}

struct NoWait {
    void operator()(uint32_t, uint64_t) const noexcept {}
};

template<class IO, class Time, class Select, class Wait = NoWait>
bool exchange(IO &io, Time now, Select select, uint32_t source, uint32_t limit,
              unsigned mode, unsigned cs, const uint8_t *tx, uint8_t *rx, unsigned count,
              Wait wait = Wait{}) {
    const auto div = divisor(source,limit);
    if (!div || mode > 3 || cs > 1 || !count || !tx || !rx || (io.rd32(0x28) & 1)) return false;
    io.wr32(8,0);
    io.wr32(0x18,0);
    io.wr32(0x1c,0);
    io.wr32(0x2c,0);
    io.wr32(0x4c,0);
    // Hardware implements either DFS or DFS_32. Check the frame width
    // while disabled and before asserting chip select.
    const uint32_t format = (mode << 6) | 7u | (7u << 16);
    io.wr32(0,format);
    const auto configured = io.rd32(0);
    if (configured != ((mode << 6) | 7u) && configured != ((mode << 6) | (7u << 16))) return false;
    io.wr32(0x14,div);
    io.wr32(0x10,1u << cs);
    (void)io.rd32(0x48);
    io.wr32(8,1);
    select(true);
    unsigned sent = 0, got = 0;
    const auto end = now() + 10000 + (uint64_t(count)*8000000*div)/source;
    bool ok = false;
    do {
        const auto sr = io.rd32(0x28);
        if ((sr & 0x60) || (io.rd32(0x34) & 0xe)) break;
        if (got == count && !(sr & 1)) { ok=true; break; }
        bool progress = false;
        if ((sr & 8) && got < sent) { rx[got++] = static_cast<uint8_t>(io.rd32(0x60)); progress = true; }
        if ((sr & 2) && sent < count && sent - got < 4) { io.wr32(0x60,tx[sent++]); progress = true; }
        if (!progress && got < sent) {
            const auto tnow = now();
            if (tnow >= end) break;
            wait(0x1eu, end - tnow); // RXFIM | RXOIM | RXUIM | TXOIM
        }
    } while (now() < end);
    io.wr32(0x2c,0);
    select(false);
    io.wr32(8,0);
    io.wr32(0x10,0);
    return ok;
}
} // namespace pectin::spi
