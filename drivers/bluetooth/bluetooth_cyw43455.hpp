#pragma once
/* Raspberry Pi 5 (BCM2712) onboard Bluetooth (Broadcom/Infineon CYW43455)
 * H4 UART driver for macOS 27.2.1.
 *
 * Works with 100% stock unmodified macOS userspace (/usr/sbin/bluetoothd, /usr/sbin/BlueTool,
 * IOSerialFamily.kext) with zero Macintosh HD disk modifications:
 *   - kern.hv_vmm_present reads 0 in bluetoothd (kernel/runtime/vmm_identity.hpp)
 *   - BCM2712 pinctrl (C0 & D0 stepping auto-detect), gio BT_ON power sequencing, uarta (16550A)
 *   - Embedded BCM4345C0.hcd firmware download, unique BD_ADDR programming, 3 Mbps H4 link
 *   - Native IORS232SerialStreamSync ("BLTH" -> /dev/cu.BLTH) with BlueTool version-probe shim
 */

namespace pectin::bt {

bool register_bluetooth() noexcept;

}  // namespace pectin::bt
