# Pectin-A733

Experimental port of [Cosmo/pectin](https://github.com/Cosmo/pectin) to **Allwinner A733 (`sun60iw2`)** SBCs (Orange Pi 4 Pro, Banana Pi BPI-M8, Radxa Cubie A7A, Radxa Cubie A7S).

> **Early Port / Work in Progress**: This repository contains the upstream Pectin codebase plus the initial `sun60iw2` platform headers, GICv3 interrupt helpers, 8250 UART0 early console, and A733 board profiles. See [docs/A733-PORT-ROADMAP.md](docs/A733-PORT-ROADMAP.md) for current status and hardware mapping.

## Target Hardware (`sun60iw2`)
- **CPU**: 6× Cortex-A55 + 2× Cortex-A76 (`MPIDR` Aff1 `0..7`)
- **GIC**: GICv3 (`GICD @ 0x03400000`, `GICR @ 0x03460000`)
- **UART0**: 8250 MMIO32 (`0x02500000`, `reg-shift=2`, `115200 8N1`)
- **Boot**: TF-A BL31 (`0x48000000`) + Mainline U-Boot / EDK2 UEFI

## Credits & License
- Based directly on **Pectin** by [Cosmo](https://github.com/Cosmo/pectin), which builds on **Project Malum** by [Cam396](https://github.com/Cam396/ProjectMalum).
- Original Pectin and Pectin-A733 code is licensed under the [MIT License](LICENSE). Third-party components retain their respective licenses (see [ACKNOWLEDGMENTS.md](ACKNOWLEDGMENTS.md)).
- No Apple binaries, IPSW files, or kernelcaches are distributed in this repository.
