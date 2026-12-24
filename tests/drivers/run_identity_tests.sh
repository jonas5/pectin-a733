#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
xcrun clang++ -std=c++20 -Wall -Wextra -Werror -O1 -fsanitize=address,undefined \
    -I"${1:?missing kernel object directory}" -Ikernel/runtime \
    kernel/runtime/vmm_identity.cpp tests/drivers/identity_host_test.cpp -o "$work/identity"
"$work/identity"
