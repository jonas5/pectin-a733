# Allwinner A733 (`sun60iw2`) Port Roadmap

`pectin-a733` adapts [Cosmo/pectin](https://github.com/Cosmo/pectin) (originally targeting Broadcom BCM2712 / Raspberry Pi 5) to Allwinner A733 SBCs (`Orange Pi 4 Pro`, `Banana Pi BPI-M8`, `Radxa Cubie A7A`, `Radxa Cubie A7S`).

## Architecture Mapping (BCM2712 -> A733)

| Subsystem | Raspberry Pi 5 (BCM2712) | Allwinner A733 (`sun60iw2`) | Status |
| --- | --- | --- | --- |
| CPU | 4x Cortex-A76 | 6x Cortex-A55 + 2x Cortex-A76 (ARMv8.2-A) | Mapped (`platform/sun60iw2/`) |
| Interrupt Controller | GIC-400 (GICv2) | GICv3 (`GICD @ 0x03400000`, `GICR @ 0x03460000`) | Header ready (`kernel/translation/gicv3.h`) |
| Early UART | PL011 (`0x107d001000` / `0x1c00030000`) | 8250 MMIO32 (`0x02500000`, reg-shift=2) | Header ready (`platform/sun60iw2/uart_log.hpp`) |
| Firmware / Boot | RPi EEPROM + `config.txt` | TF-A BL31 (`0x48000000`) + Mainline U-Boot / EDK2 UEFI | Existing A733 boot stack |
| Ethernet | RP1 GbE | GMAC-210 (`0x04500000`, 32-bit DMA) + RTL8211F / Maxio | Planned IOKit kext |
| USB / NVMe | RP1 XHCI + BCM2712 PCIe | Allwinner DWC3 (`0x06a00000`) + PCIe RC + `combophy` | Planned IOKit kexts |
| Display / GPU | HDMI + VideoCore VII (Metal) | DE v352 + TCON + HDMI/eDP + PowerVR BXM-4-64 | GOP framebuffer first; no PowerVR Metal yet |
| Wi-Fi / BT | Broadcom CYW43455 | AIC8800 (SDIO / USB) | No macOS driver |

## Milestones

1. **Milestone 1 (Current)**: Upstream Pectin base imported with `platform/sun60iw2/` hardware map, 8250 UART0 log helpers, GICv3 translation header, and `sun60iw2_edt.py` board profiles.
2. **Milestone 2**: Wire `kernel/shim/el2.c` + `kernel/translation/` to `gicv3.h` and `uart_log.hpp`, and boot XNU kernelcache to early serial output via EDK2 / U-Boot on A733.
3. **Milestone 3**: Minimal IOKit storage/USB/GMAC-210 drivers and GOP framebuffer display.

## Build Host Note
- Full Mach-O kernelcache patching, IOKit kext compilation, and `pectin-prepare` require an **Apple Silicon Mac** with Xcode (`xcrun clang`, `codesign`).
- Linux hosts can validate platform headers, Python EDT/device-tree tooling, and cross-compile bare-metal EL2/AArch64 components.
