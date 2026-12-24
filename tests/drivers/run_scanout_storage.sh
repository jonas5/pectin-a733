#!/bin/sh
# SPDX-License-Identifier: MIT
set -eu
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
"${CXX:-c++}" -std=c++20 -Wall -Wextra -Werror -Wconversion -Wshadow -fno-exceptions -fno-rtti \
    -O1 -fsanitize=address,undefined -fno-sanitize-recover=all -UNDEBUG \
    -Idrivers/display -Itests/drivers/scanout_storage_mock tests/drivers/scanout_storage_test.cpp -o "$work/check"
"$work/check"
echo "PASS display storage allocation, rollback and release"
