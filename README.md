# Pectin-A733

> **Status: On Hiatus (Missing Hardware & SoC Limits)** — The open-source `sun60iw2` bootloader, bare-metal SMP/GICv3/MMU/FB probe, Apple DeviceTree (`ADT`) generator, and `BootArguments` packer have been verified on live Banana Pi BPI-M8 hardware. Further progress (building the local `26B131` `vma2` kernelcache and developing `sun60iw2` IOKit drivers) is currently on hiatus due to not having Apple Silicon Mac hardware available for local macOS image preparation.
>
> **Sidenote for A733 SBC owners**: Allwinner A733 (`sun60iw2`, Cortex-A55 + Cortex-A76) is **ARMv8.2-A without Pointer Authentication (`FEAT_PAuth`/PAC)**, and A733 SBCs (such as the 4 GB Banana Pi BPI-M8) do not ship with the **16 GB+ RAM** and PAC required by alternative in-Linux XNU approaches like [AFK-surf/xnulinux](https://github.com/AFK-surf/xnulinux). A bare-metal `Cosmo/pectin`-style port also still requires an Apple Silicon Mac locally to prepare `26B131` `vma2` images and `sun60iw2`-specific IOKit drivers.

Experimental port of [Cosmo/pectin](https://github.com/Cosmo/pectin) to **Allwinner A733 (`sun60iw2`)** SBCs (Orange Pi 4 Pro, Banana Pi BPI-M8, Radxa Cubie A7A, Radxa Cubie A7S).

> **Early Port / Work in Progress**: This repository contains the upstream Pectin codebase plus the `sun60iw2` platform headers, GICv3 interrupt helpers, 8250 UART0 early console, A733 board profiles, and bare-metal boot probe (`platform/sun60iw2/boot-probe`). See [docs/A733-PORT-ROADMAP.md](docs/A733-PORT-ROADMAP.md) for current status and hardware mapping.

## Target Hardware (`sun60iw2`)
- **CPU**: 6× Cortex-A55 + 2× Cortex-A76 (`MPIDR` Aff1 `0..7`, ARMv8.2-A, no PAC, native 4K/16K/64K MMU granules)
- **GIC**: GICv3 (`GICD @ 0x03400000`, `GICR @ 0x03460000`)
- **UART0**: 8250 MMIO32 (`0x02500000`, `reg-shift=2`, `115200 8N1`)
- **Boot**: TF-A BL31 (`0x48000000`) + Mainline U-Boot / EDK2 UEFI

## Credits & License
- Based directly on **Pectin** by [Cosmo](https://github.com/Cosmo/pectin), which builds on **Project Malum** by [Cam396](https://github.com/Cam396/ProjectMalum).
- Original Pectin and Pectin-A733 code is licensed under the [MIT License](LICENSE). Third-party components retain their respective licenses (see [ACKNOWLEDGMENTS.md](ACKNOWLEDGMENTS.md)).
- No Apple binaries, IPSW files, or kernelcaches are distributed in this repository.

## Intended Use, Safety-Critical Applications & Commercial Engineering

- **Community & Feasibility Scope:** This repository provides experimental bootloader probes, device-tree generators, and platform bring-up code intended for personal, educational, research, and initial hardware feasibility evaluation on `sun60iw2` SBCs.
- **Commercial & Industrial Engineering:** Public source code remains governed by its open-source licenses ([LICENSE](LICENSE) and [ACKNOWLEDGMENTS.md](ACKNOWLEDGMENTS.md)), including all rights of commercial use, modification, and redistribution. Commercial deployment does not constitute an entitlement to engineering assistance, custom SoM/carrier-board enablement, production qualification, or ongoing maintenance from the maintainer; such services are available only through separately negotiated commercial engineering arrangements.
- **Safety-Critical & High-Reliability Applications:** These experimental builds are **not** developed, validated, or certified for safety-critical or high-reliability operation (including medical/life-support, railway control, aviation/aerospace, nuclear/critical infrastructure, military/defense, weapons, or UAV/autonomous flight-control systems). Any organization independently adapting the software for regulated applications is responsible for its own validation, compliance, risk assessment, and licensing obligations.
