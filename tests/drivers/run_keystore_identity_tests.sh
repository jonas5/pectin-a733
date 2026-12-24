#!/bin/sh
set -eu
H=$(cd "$(dirname "$0")" && pwd)
SRC=$(dirname "$H")
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
/usr/bin/clang++ -std=c++20 -O1 -g -Wall -Wextra -Werror -Wconversion -Wsign-conversion \
    -fsanitize=address,undefined -I "$SRC/../kernel/runtime" \
    "$H/keystore_identity_test.cpp" -o "$W/keystore_identity_test"
"$W/keystore_identity_test"
