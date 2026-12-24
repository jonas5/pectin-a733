"""Allwinner A733 (sun60iw2) hardware descriptors for Apple Device Tree (EDT) generation."""
from dataclasses import dataclass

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
