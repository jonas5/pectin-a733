#pragma once
#include "firmware_tree.hpp"
#include "xhci_handoff.hpp"

// DWC3 core settings from an RP1 USB node of the Pi firmware tree. The
// firmware merges config.txt overlays first, so this reads the board's
// final description.
namespace pectin::xhci {
inline host::Tuning tuning(firmware::Tree t, const char *node) noexcept {
    const auto has = [&](const char *key) { return t.get(node, key).bytes != nullptr; };
    const auto byte = [&](const char *key) -> uint8_t {
        const auto v = t.get(node, key);
        return v.size == 1 ? v.bytes[0] : 0;
    };
    host::Tuning out{};
    out.pipe_limit = byte("snps,axi-pipe-limit");
    out.tx_burst = byte("snps,tx-max-burst");
    out.tx_packets = byte("snps,tx-thr-num-pkt");
    out.rx_detect_p3_off = has("snps,dis_rxdet_inp3_quirk");
    out.nak_fs = has("snps,enhanced-nak-fs-quirk");
    out.park_ss = has("snps,parkmode-disable-ss-quirk");
    out.park_hs = has("snps,parkmode-disable-hs-quirk");
    out.park_fsls = has("snps,parkmode-disable-fsls-quirk");
    return out;
}
} // namespace pectin::xhci
