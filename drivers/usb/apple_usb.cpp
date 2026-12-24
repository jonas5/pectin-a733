/* Adapted from Cam396/ProjectMalum (MIT), copyright (c) 2026 cam396.
 * See docs/apple-usb.md and third_party/licenses/cam396.txt. */
#include "apple_usb_bridge.hpp"
#include "xhci_handoff.hpp"
#include "platform.hpp"
#include "rp1_endpoint.hpp"
#include "rp1_msi.hpp"
#include "boot_device.hpp"

namespace pectin::apple_usb {
namespace {

constinit Bridge bridge;

struct ControllerInfo {
    uint64_t offset;
    unsigned line;
    constexpr uint32_t intid() const { return rp1::msi::intid(line); }
};
constexpr ControllerInfo kControllers[kFunctions] = {
    {0x200000ULL, rp1::msi::usb0},
    {0x300000ULL, rp1::msi::usb1},
};

// AppleVirtualPlatformPCIEMSIController requires a valid frame even
// though both PCI functions use INTA.
constexpr uint32_t kMsiTyper = 0x80000000u | (1000u << 16) | 8u;

enum InitState : unsigned { idle, starting, ready, failed };
unsigned init_state;

struct ActiveHost {
    void *owner;
    MmioRegion mmio;
    uint32_t usbsts;
    unsigned interrupters;
    bool online;
};
constinit ActiveHost hosts[kFunctions]{};

bool bring_up() {
    xhci::host::Tuning tuning[kFunctions]{};
    const auto mask = bootdev::usb_interrupts(tuning);
    if (!mask) return false;
    const auto base = rp1::acquire().base;
    if (!base || !rp1::msi::prepare(base)) return false;
    for (unsigned i = 0; i < kFunctions; ++i) {
        if (!(mask & (1u << i))) continue;
        const auto &host = kControllers[i];
        auto &active = hosts[i];
        if (!active.mmio.map(base + host.offset, 0x10000)) continue;
        const auto caps = xhci::host::probe(active.mmio, tuning[i]);
        if (!caps.valid() || !caps.dwc3() || caps.runtime > 0xffdc || !(active.mmio.rd32(0x10) & 1) ||
            !caps.interrupters || caps.interrupters > rp1::msi::usbLines)
            continue;
        xhci::host::Controller controller{active.mmio, caps, kpi_IODelay};
        active.usbsts = caps.operational + 4u;
        active.interrupters = caps.interrupters;
        active.online = controller.prepareHandoff() &&
                        rp1::msi::route(host.line, host.line, rp1::msi::Trigger::level, caps.interrupters);
        klog("[pectin:apple-usb] xHCI%u DWC3 %#x MSI-X %u level(%u) ready %u\n", i, caps.synopsys, host.line,
             caps.interrupters, unsigned(active.online));
    }
    return hosts[0].online || hosts[1].online;
}

// The PCI resolver publishes legacy INTA as level-triggered. Keep its GIC
// controller reference and give just this nub the MIP0 edge specifier.
bool publish_interrupt(void *provider, uint32_t vector) {
    if (kpi_AppleVirtualPlatformPCIEInterruptResolver_setDeviceInterrupts(nullptr, provider, &vector, 1) !=
        kIOReturnSuccess)
        return false;
    const uint32_t specifier[] = {vector, 0};
    auto *data = reinterpret_cast<OSObject *>(kpi_OSData_withBytes(specifier, sizeof(specifier)));
    if (!data) return false;
    auto *array = kpi_OSArray_withCapacity(1);
    auto *obj = reinterpret_cast<OSObject *>(array);
    const bool ok = array && kpi_OSArray_setObject(array, data) &&
                    kpi_IORegistryEntry_setPropObj(provider, "IOInterruptSpecifiers", obj);
    if (obj) kpi_OSObject_release(obj);
    kpi_OSObject_release(data);
    return ok;
}

} // namespace

// Shared by the GIC MSI region and PCI bridge in the device tree.
extern "C" __attribute__((section(".rodata.apple_usb_msi_frame"), aligned(4096), used))
const uint32_t pectin_apple_usb_msi_frame[1024] = {0u, 0u, kMsiTyper};

// Narrow PCI configuration reads return zero-extended values.
extern "C" uint32_t pectin_apple_usb_cfg_read32(void *, uint32_t space, uint32_t offset) {
    return bridge.read(space, offset & 0xFCu, 4u);
}
extern "C" uint32_t pectin_apple_usb_cfg_read16(void *, uint32_t space, uint32_t offset) {
    return bridge.read(space, offset & 0xFEu, 2u);
}
extern "C" uint32_t pectin_apple_usb_cfg_read8(void *, uint32_t space, uint32_t offset) {
    return bridge.read(space, offset & 0xFFu, 1u);
}
extern "C" void pectin_apple_usb_cfg_write32(void *, uint32_t space, uint32_t offset, uint32_t v) {
    bridge.write(space, offset & 0xFCu, 4u, v);
}
extern "C" void pectin_apple_usb_cfg_write16(void *, uint32_t space, uint32_t offset, uint32_t v) {
    bridge.write(space, offset & 0xFEu, 2u, v & 0xFFFFu);
}
extern "C" void pectin_apple_usb_cfg_write8(void *, uint32_t space, uint32_t offset, uint32_t v) {
    bridge.write(space, offset & 0xFFu, 1u, v & 0xFFu);
}

/* IOPCIBridge::resolveLegacyInterrupts calls resolvePCIInterrupt(provider, deviceNum, pin, &irq). */
extern "C" IOReturn pectin_apple_usb_resolve_irq(void *, void *, uint32_t device, uint32_t pin,
                                                 uint32_t *irq) {
    if (!irq) return kIOReturnBadArgument;
    const int c = pin == 0u ? bridge.controller(device) : -1;
    if (c < 0) return kIOReturnUnsupported;
    *irq = kControllers[c].intid();
    return kIOReturnSuccess;
}

// The resolver's setDeviceInterrupts method only uses the provider and
// vectors. The build checks that contract and the space offset.
extern "C" bool pectin_apple_usb_prestart(void *self, void *provider) {
    if (!self || !provider) return false;
    constexpr unsigned spaceOffset = 168;
    const auto space =
        *reinterpret_cast<const volatile uint32_t *>(static_cast<const uint8_t *>(provider) + spaceOffset);
    const auto addr = Bridge::decode(space, 0);
    const int c = bridge.controller(addr.dev);
    if (addr.bus || addr.fn || c < 0) return false;
    unsigned expected = idle;
    if (__atomic_compare_exchange_n(&init_state, &expected, starting, false, __ATOMIC_ACQ_REL,
                                    __ATOMIC_ACQUIRE)) {
        const bool ok = bring_up();
        __atomic_store_n(&init_state, ok ? ready : failed, __ATOMIC_RELEASE);
    } else {
        while (__atomic_load_n(&init_state, __ATOMIC_ACQUIRE) == starting) kpi_IOSleep(1);
    }
    if (__atomic_load_n(&init_state, __ATOMIC_ACQUIRE) != ready || !hosts[c].online) return false;
    if (!publish_interrupt(provider, kControllers[c].intid())) return false;
    __atomic_store_n(&hosts[c].owner, self, __ATOMIC_RELEASE);
    return true;
}

// Re-arm RP1's level-triggered MSI-X latches once AppleUSBXHCI::interruptOccurred
// has drained every interrupter ring and cleared EHB. Reading USBSTS flushes prior
// posted PCIe writes so DWC3's level outputs reflect the updated rings first.
extern "C" void pectin_apple_usb_ack_irq(void *self) {
    if (!self) return;
    for (unsigned i = 0; i < kFunctions; ++i) {
        if (__atomic_load_n(&hosts[i].owner, __ATOMIC_ACQUIRE) != self) continue;
        if (!hosts[i].online) return;
        (void)hosts[i].mmio.rd32(hosts[i].usbsts);
        const unsigned base_line = kControllers[i].line;
        for (unsigned k = 0; k < hosts[i].interrupters; ++k) rp1::msi::acknowledge(base_line + k);
        return;
    }
}

__asm__(".pushsection .text.apple_usb_hooks,\"ax\"\n"
        ".p2align 2\n"
        ".globl pectin_apple_usb_xhcipci_start_hook\n"
        "pectin_apple_usb_xhcipci_start_hook:\n"
        "  stp  x29, x30, [sp, #-32]!\n"
        "  mov  x29, sp\n"
        "  stp  x0, x1, [sp, #16]\n"
        "  bl   pectin_apple_usb_prestart\n"
        "  cbz  w0, 1f\n"
        "  ldp  x0, x1, [sp, #16]\n"
        "  ldp  x29, x30, [sp], #32\n"
        "  b    kpi_AppleUSBXHCIPCI_start + 4\n"
        "1:\n"
        "  ldp  x29, x30, [sp], #32\n"
        "  ret\n"
        "\n"
        ".globl pectin_apple_usb_interrupt_hook\n"
        "pectin_apple_usb_interrupt_hook:\n"
        "  stp  x29, x30, [sp, #-32]!\n"
        "  mov  x29, sp\n"
        "  str  x0, [sp, #16]\n"
        "  bl   kpi_AppleUSBXHCI_interruptOccurred + 4\n"
        "  ldr  x0, [sp, #16]\n"
        "  bl   pectin_apple_usb_ack_irq\n"
        "  ldp  x29, x30, [sp], #32\n"
        "  ret\n"
        "\n"
        ".popsection\n");

} // namespace pectin::apple_usb
