#pragma once
#include "firmware_tree.hpp"
#include "rp1_msi.hpp"

namespace pectin::rp1 {
inline bool supportsMsi(firmware::Tree t) {
    using namespace firmware;
    constexpr auto m = "/axi/msi-controller@1000130000";
    constexpr auto rc = "/axi/pcie@1000120000";
    const auto gic = t.ph("/soc@107c000000/interrupt-controller@7fff9000");
    const auto ranges = t.get(rc, "dma-ranges");
    constexpr uint32_t addrHi = msi::messageAddress >> 32, addrLo = uint32_t(msi::messageAddress);
    constexpr uint32_t baseHi = msi::mipBase >> 32, baseLo = uint32_t(msi::mipBase);
    if (!gic || !t.ph(m) || !t.enabled(m) || !text(t.get(m, "compatible"), "brcm,bcm2712-mip") ||
        !cells(t.get(rc, "msi-parent"), {t.ph(m)}) ||
        !cells(t.get(m, "reg"), {baseHi, baseLo, 0u, msi::mipSize, addrHi, addrLo, 0u, 0x1000u}) ||
        !cells(t.get(m, "msi-ranges"), {gic, 0u, 128u, 1u, msi::vectorCount}) ||
        !cells(t.get(m, "brcm,msi-offset"), {0u}))
        return false;
    for (unsigned i = 0; i + 28 <= ranges.size; i += 28)
        if (cells({ranges.bytes + i, 28}, {0x3000000u, addrHi, addrLo, baseHi, baseLo, 0u, 0x1000u}))
            return true;
    return false;
}

// PCIe1 signals MSIs through MIP1, as the firmware tree describes it.
inline bool pcie1Msi(firmware::Tree t) {
    using namespace firmware;
    constexpr auto pcie = "/axi/pcie@1000110000", mip = "/axi/msi-controller@1000131000";
    constexpr uint32_t addrHi = msi::messageAddress >> 32, addrLo = uint32_t(msi::messageAddress);
    constexpr uint32_t baseHi = msi::mip1Base >> 32, baseLo = uint32_t(msi::mip1Base);
    const auto ranges = t.get(mip, "msi-ranges");
    // PCIe1's own status does not matter: the NVMe driver brings the link up itself.
    return text(t.get(pcie, "compatible"), "brcm,bcm2712-pcie") && t.ph(mip) &&
           cells(t.get(pcie, "msi-parent"), {t.ph(mip)}) && t.enabled(mip) &&
           text(t.get(mip, "compatible"), "brcm,bcm2712-mip") &&
           cells(t.get(mip, "reg"), {baseHi, baseLo, 0u, msi::mipSize, addrHi, addrLo, 0u, 0x1000u}) &&
           cells(t.get(mip, "brcm,msi-offset"), {msi::nvmeVector}) && ranges.size == 20 &&
           cells({ranges.bytes + 4, 16}, {0u, msi::nvmeIntid - 32 - msi::nvmeVector, 1u, 8u});
}

// The Ethernet controller's level-high source, as the firmware tree wires it.
inline bool ethInterrupt(firmware::Tree t) {
    using namespace firmware;
    constexpr auto rp = "/axi/pcie@1000120000/rp1";
    constexpr auto node = "/axi/pcie@1000120000/rp1/ethernet@100000";
    return supportsMsi(t) && t.enabled(rp) && t.ph(rp) && cells(t.get(rp, "interrupt-parent"), {t.ph(rp)}) &&
           t.enabled(node) && text(t.get(node, "compatible"), "raspberrypi,rp1-gem\0cdns,macb") &&
           cells(t.get(node, "interrupts"), {msi::eth, 4u});
}

inline constexpr const char *usbNodes[2] = {"/axi/pcie@1000120000/rp1/usb@200000",
                                             "/axi/pcie@1000120000/rp1/usb@300000"};

inline unsigned usbInterrupts(firmware::Tree t) {
    using namespace firmware;
    constexpr auto rp = "/axi/pcie@1000120000/rp1";
    if (!supportsMsi(t) || !t.enabled("/axi/pcie@1000120000") || !t.enabled(rp) || !t.ph(rp) ||
        !cells(t.get(rp, "interrupt-parent"), {t.ph(rp)}))
        return 0;
    const auto host = [&](const char *node, uint32_t address, uint32_t line) {
        return t.enabled(node) && text(t.get(node, "compatible"), "snps,dwc3") &&
               text(t.get(node, "dr_mode"), "host") &&
               cells(t.get(node, "reg"), {0xc0u, address, 0u, 0x100000u}) &&
               cells(t.get(node, "interrupts"), {line, 1u});
    };
    return (host(usbNodes[0], 0x40200000, msi::usb0) ? 1u : 0u) |
           (host(usbNodes[1], 0x40300000, msi::usb1) ? 2u : 0u);
}
} // namespace pectin::rp1
