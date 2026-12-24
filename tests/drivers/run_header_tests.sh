#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
xcrun clang++ -std=c++20 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
  -Idrivers/gpio -Idrivers/i2c -Idrivers/spi -Idrivers/serial -Idrivers/wifi -Iplatform/bcm2712 \
  tests/drivers/header_test.cpp -o "$work/header"
"$work/header"
xcrun clang++ -std=c++20 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
  -Idrivers/wifi -Idrivers/usb -Iplatform/bcm2712 tests/drivers/header_tree_test.cpp kernel/shim/console.cpp -o "$work/tree"
xcrun clang++ -std=c++20 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
  -Idrivers/gpio -Iplatform/bcm2712 tests/drivers/rp1_test.cpp -o "$work/rp1"
"$work/rp1"
firmware=${2:-inputs/firmware/bcm2712-rpi-5-b.dtb}
xcrun clang++ -std=c++20 -Wall -Wextra -Werror -O1 -g -fsanitize=address,undefined \
  -Idrivers/wifi -Iplatform/bcm2712 tests/drivers/led_tree_test.cpp -o "$work/led"
# Triggers: 0 none, 1 default-on, 2 mmc0, 3 heartbeat, 4 timer, 5 other. Start: 0 off, 1 on, 2 keep.
act=/leds/led-act
cases=
for source in "${firmware%/*}"/bcm2712*.dtb; do cases="$cases $source:1,9,1,2,0"; done
cp "$firmware" "$work/beat"
fdtput -t s "$work/beat" $act linux,default-trigger heartbeat
fdtput -t s "$work/beat" $act default-state keep
cp "$firmware" "$work/high"
fdtput -t x "$work/high" $act gpios $(fdtget -t x "$firmware" $act gpios | sed 's/ 1$/ 0/')
fdtput -t s "$work/high" $act linux,default-trigger cpu
cp "$firmware" "$work/rp1"
fdtput -t x "$work/rp1" $act gpios $(fdtget -t x "$firmware" /soc@107c000000/gpio@7d508500 phandle) 2a 0
cp "$firmware" "$work/none"
fdtput -d "$work/none" $act linux,default-trigger
fdtput -t s "$work/none" $act default-state on
"$work/led" $cases "$work/beat:1,9,1,3,2" "$work/high:1,9,0,5,0" "$work/rp1:0,0,0,0,0" "$work/none:1,9,1,0,1"
root=/axi/pcie@1000120000/rp1
for source in "${firmware%/*}"/bcm2712*.dtb; do
    cp "$source" "$work/on"
    for node in serial@30000 i2c@74000 spi@50000; do
        fdtput -t s "$work/on" "$root/$node" status okay
    done
    cp "$work/on" "$work/debug"
    fdtput -t s "$work/debug" /aliases console "$root/serial@30000"
    cp "$work/on" "$work/conflict"
    fdtput -t s "$work/conflict" "$root/serial@3c000" status okay
    cp "$work/on" "$work/miswired"
    fdtput -t x "$work/miswired" "$root/serial@30000" pinctrl-0 0
    cp "$work/on" "$work/disabled"
    fdtput -t s "$work/disabled" /soc@107c000000/serial@7d001000 status disabled
    for target in on debug disabled; do
        fdtput -t s "$work/$target" /chosen bootargs "console=serial0,115200 quiet root=PARTUUID=11111111-2222-3333-4444-555555555555"
    done
    "$work/tree" "$source" "$work/on" "$work/debug" "$work/conflict" "$work/miswired" "$work/disabled"
    echo "PASS ${source##*/} header configuration"
done
