#!/bin/sh
set -eu
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
xcrun clang -std=c11 -O1 -fsanitize=address,undefined -Wall -Wextra -Werror \
    -Ikernel/translation -Ikernel/shim tests/cpu/platform.c -o "$work/platform"
"$work/platform"
xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -Wno-format -Ikernel/translation tests/cpu/arithmetic.c -o "$work/arithmetic"
"$work/arithmetic"
xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -Wno-format -Ikernel/translation tests/cpu/x86_float.c \
    kernel/translation/x86_float.S -o "$work/x86_float"
"$work/x86_float"
xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -Ikernel/translation tests/cpu/rosetta_hook.c \
    tools/rosetta/hook.c kernel/translation/x86_float.S -o "$work/rosetta_hook"
"$work/rosetta_hook"
