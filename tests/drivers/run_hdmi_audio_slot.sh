#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
sed -n '/^#define vlog(/,$p' platform/bcm2712/uart_log.hpp > "$work/uart_log.hpp"
xcrun clang++ -std=c++20 -Wall -Wextra -Werror -O1 -g \
    -fsanitize=address,undefined -fno-sanitize-recover=all -I"$work" \
    -Itests/drivers/hdmi_audio_mock -Idrivers/display -Idrivers/audio -Iplatform/bcm2712 \
    tests/drivers/hdmi_audio_slot_test.cpp -o "$work/check"
"$work/check"
xcrun clang++ -std=c++20 -Wall -Wextra -Werror -O1 -g \
    -fsanitize=address,undefined -fno-sanitize-recover=all -Idrivers/audio \
    tests/drivers/record_loan_test.cpp -o "$work/record_loan"
"$work/record_loan"
echo "PASS record loan, partial writes and owner changes"
