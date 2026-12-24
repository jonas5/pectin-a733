#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
xcrun clang++ -std=c++20 -Idrivers/display -Iplatform/bcm2712 -Wall -Wextra -Werror \
    -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
    tests/drivers/display_properties_test.cpp -o "$work/check"
"$work/check"
echo "PASS display clock and EDID mailbox transactions"
xcrun clang++ -std=c++20 -Idrivers/display -Wall -Wextra -Werror \
    -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
    tests/drivers/monitor_controller_test.cpp -o "$work/ddc"
"$work/ddc"
echo "PASS HDMI monitor reads and SCDC writes"
xcrun clang++ -std=c++20 -Idrivers/display -Wall -Wextra -Werror \
    -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
    tests/drivers/edid_extension_test.cpp -o "$work/extension"
"$work/extension"
echo "PASS EDID block count and DisplayID extension"
