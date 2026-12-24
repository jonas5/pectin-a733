#pragma once
#include <stdint.h>

// Verified physical memory map and topology for Allwinner A733 (sun60iw2).
namespace pectin::sun60iw2 {

inline constexpr uint64_t kDramBase = 0x40000000ULL;
inline constexpr uint64_t kBl31ReservedBase = 0x48000000ULL;
inline constexpr uint64_t kBl31ReservedSize = 0x01000000ULL; // 16 MiB

// 8250-compatible UART0 (reg-io-width = 4, reg-shift = 2)
inline constexpr uint64_t kUart0Base = 0x02500000ULL;
inline constexpr uint32_t kUart0Size = 0x400u;

// GICv3 Distributor & Redistributor (6x Cortex-A55 + 2x Cortex-A76)
inline constexpr uint64_t kGicdBase = 0x03400000ULL;
inline constexpr uint64_t kGicrBase = 0x03460000ULL;
inline constexpr uint64_t kGicrStride = 0x20000ULL; // 128 KiB per CPU
inline constexpr uint32_t kCpuCount = 8u;
inline constexpr uint32_t kLittleCpuCount = 6u; // MPIDR Aff1 0..5 (Cortex-A55)
inline constexpr uint32_t kBigCpuStart = 6u;    // MPIDR Aff1 6..7 (Cortex-A76)

// Core SoC controllers
inline constexpr uint64_t kPinctrlBase = 0x02000000ULL;
inline constexpr uint64_t kCcuBase = 0x02001000ULL;
inline constexpr uint64_t kWdtBase = 0x02050000ULL;
inline constexpr uint64_t kRPinctrlBase = 0x07025000ULL;
inline constexpr uint64_t kPck600Base = 0x07060000ULL;

// Storage, USB, Networking
inline constexpr uint64_t kMmc0Base = 0x04020000ULL; // microSD
inline constexpr uint64_t kMmc1Base = 0x04021000ULL; // SDIO Wi-Fi
inline constexpr uint64_t kMmc2Base = 0x04022000ULL; // eMMC
inline constexpr uint64_t kUsbUdcBase = 0x04100000ULL;
inline constexpr uint64_t kUsbEhci0Base = 0x04101000ULL;
inline constexpr uint64_t kUsbEhci1Base = 0x04200000ULL;
inline constexpr uint64_t kUsb3Dwc3Base = 0x06a00000ULL;
inline constexpr uint64_t kGmac0Base = 0x04500000ULL; // 32-bit DMA (< 4 GiB)

// Display Engine, TCON, HDMI, eDP
inline constexpr uint64_t kDeBase = 0x05000000ULL;
inline constexpr uint64_t kHdmi0Base = 0x05520000ULL;
inline constexpr uint64_t kEdp0Base = 0x05720000ULL;
inline constexpr uint64_t kTcon3Base = 0x05730000ULL;
inline constexpr uint64_t kTcon4Base = 0x05731000ULL;

// Arch timer runs at 24.00 MHz on sun60iw2
inline constexpr uint64_t kArchTimerHz = 24000000ULL;

} // namespace pectin::sun60iw2
