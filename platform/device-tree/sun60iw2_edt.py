"""Allwinner A733 (sun60iw2) hardware descriptors and Apple DeviceTree (ADT) builder."""
from __future__ import annotations

from dataclasses import dataclass
import struct

from appledt import DeviceTree


@dataclass(frozen=True)
class A733BoardProfile:
    name: str
    compatible: str
    phy_driver: str
    wifi_bus: str
    has_edp: bool = False
    has_hdmi: bool = True


BOARDS = {
    "orangepi-4-pro": A733BoardProfile(
        name="Orange Pi 4 Pro",
        compatible="xunlong,orangepi-4-pro",
        phy_driver="realtek-rtl8211f",
        wifi_bus="sdio-aic8800d80",
    ),
    "bananapi-m8": A733BoardProfile(
        name="Banana Pi BPI-M8",
        compatible="sinovoip,bpi-m8",
        phy_driver="realtek-rtl8211f",
        wifi_bus="sdio-aic8800d80",
    ),
    "radxa-a7a": A733BoardProfile(
        name="Radxa Cubie A7A",
        compatible="radxa,cubie-a7a",
        phy_driver="maxio-mae0621a",
        wifi_bus="usb-aic8800",
    ),
    "radxa-a7s": A733BoardProfile(
        name="Radxa Cubie A7S",
        compatible="radxa,cubie-a7s",
        phy_driver="maxio-mae0621a",
        wifi_bus="usb-aic8800",
        has_edp=True,
        has_hdmi=False,
    ),
}

SUN60IW2_MMIO = {
    "uart0": (0x02500000, 0x400),
    "gicd": (0x03400000, 0x10000),
    "gicr": (0x03460000, 0x100000),
    "pinctrl": (0x02000000, 0x1000),
    "ccu": (0x02001000, 0x1000),
    "wdt": (0x02050000, 0x100),
    "mmc0": (0x04020000, 0x1000),
    "mmc2": (0x04022000, 0x1000),
    "gmac0": (0x04500000, 0x10000),
    "usb3_dwc3": (0x06a00000, 0x10000),
    "de": (0x05000000, 0x400000),
    "hdmi0": (0x05520000, 0x10000),
    "edp0": (0x05720000, 0x10000),
}


def _pack_props(props: list[tuple[str, bytes]]) -> bytearray:
    buf = bytearray()
    for name, val in props:
        nb = name.encode()
        assert len(nb) < 32
        buf += nb.ljust(32, b"\0")
        buf += struct.pack("<I", len(val))
        buf += val + b"\0" * (-len(val) & 3)
    return buf


def _pack_node(props: list[tuple[str, bytes]], children: list[bytes] = ()) -> bytes:
    out = bytearray(struct.pack("<II", len(props), len(children)))
    out += _pack_props(props)
    for child in children:
        out += child
    return bytes(out)


def _cstr(s: str) -> bytes:
    return s.encode() + b"\0"


def _u32(v: int) -> bytes:
    return struct.pack("<I", v)


def _u64(v: int) -> bytes:
    return struct.pack("<Q", v)


def _reg_pairs(*pairs: tuple[int, int]) -> bytes:
    out = bytearray()
    for base, size in pairs:
        out += struct.pack("<QQ", base, size)
    return bytes(out)


def build_sun60iw2_adt(
    board_key: str = "bananapi-m8",
    dram_base: int = 0x40000000,
    dram_size: int = 0x100000000,
    fb_addr: int = 0xFF7F7000,
    fb_width: int = 1920,
    fb_height: int = 1080,
    bootargs: str = "console=ttyS0,115200 -v",
) -> bytes:
    """Build a minimal Apple DeviceTree (ADT) blob for an Allwinner A733 board."""
    board = BOARDS[board_key]

    chosen = _pack_node([
        ("name", _cstr("chosen")),
        ("bootargs", _cstr(bootargs)),
        ("dram-base", _u64(dram_base)),
        ("dram-size", _u64(dram_size)),
    ])

    cpu_nodes = []
    for cpu in range(8):
        mpidr_aff1 = cpu << 8
        core_type = "cortex-a76" if cpu >= 6 else "cortex-a55"
        cpu_nodes.append(_pack_node([
            ("name", _cstr(f"cpu{cpu}")),
            ("device_type", _cstr("cpu")),
            ("compatible", _cstr(f"arm,{core_type}")),
            ("reg", _u32(mpidr_aff1)),
            ("timebase-frequency", _u32(24000000)),
        ]))

    cpus = _pack_node([
        ("name", _cstr("cpus")),
        ("#address-cells", _u32(1)),
        ("#size-cells", _u32(0)),
    ], cpu_nodes)

    uart0 = _pack_node([
        ("name", _cstr("uart0")),
        ("compatible", _cstr("ns16550a")),
        ("reg", _reg_pairs(SUN60IW2_MMIO["uart0"])),
        ("reg-shift", _u32(2)),
        ("reg-io-width", _u32(4)),
    ])

    aic = _pack_node([
        ("name", _cstr("aic")),
        ("compatible", _cstr("arm,gic-v3")),
        ("reg", _reg_pairs(SUN60IW2_MMIO["gicd"], SUN60IW2_MMIO["gicr"])),
    ])

    gmac0 = _pack_node([
        ("name", _cstr("gmac0")),
        ("compatible", _cstr("allwinner,sunxi-gmac-210")),
        ("reg", _reg_pairs(SUN60IW2_MMIO["gmac0"])),
        ("phy-driver", _cstr(board.phy_driver)),
    ])

    usb3 = _pack_node([
        ("name", _cstr("usb3")),
        ("compatible", _cstr("snps,dwc3")),
        ("reg", _reg_pairs(SUN60IW2_MMIO["usb3_dwc3"])),
    ])

    mmc0 = _pack_node([
        ("name", _cstr("mmc0")),
        ("compatible", _cstr("allwinner,sun20i-d1-mmc")),
        ("reg", _reg_pairs(SUN60IW2_MMIO["mmc0"])),
    ])

    display = _pack_node([
        ("name", _cstr("display")),
        ("compatible", _cstr("simple-framebuffer")),
        ("reg", _reg_pairs((fb_addr, fb_width * fb_height * 4))),
        ("width", _u32(fb_width)),
        ("height", _u32(fb_height)),
        ("stride", _u32(fb_width * 4)),
    ])

    arm_io = _pack_node([
        ("name", _cstr("arm-io")),
        ("#address-cells", _u32(2)),
        ("#size-cells", _u32(2)),
    ], [uart0, aic, gmac0, usb3, mmc0, display])

    root = _pack_node([
        ("name", _cstr("device-tree")),
        ("model", _cstr(board.name)),
        ("compatible", _cstr(f"{board.compatible}\0allwinner,sun60i-a733")),
        ("#address-cells", _u32(2)),
        ("#size-cells", _u32(2)),
    ], [chosen, cpus, arm_io])

    # Validate round-trip through Apple DeviceTree parser
    dt = DeviceTree(root)
    return dt.serialize()
