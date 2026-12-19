#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
out="$(mktemp -d)"
trap 'rm -rf "$out"' EXIT HUP INT TERM
"${CC:-cc}" -std=c11 -O2 -Wall -Wextra -Werror tests/test_tls_hw_random.c -o "$out/test"
"$out/test"
# Also compile the exact freestanding production source for the i386 kernel.
"${CC:-cc}" -std=c11 -m32 -O2 -ffreestanding -fno-pic -fno-pie -fno-stack-protector \
    -Wall -Wextra -Werror -c tls/hw_random.c -o "$out/production.o"
echo "PASS: freestanding i386 RNG object compiled"
