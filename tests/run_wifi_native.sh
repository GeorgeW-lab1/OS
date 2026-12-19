#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
bear=third_party/bearssl-0.6
make -C "$bear" -j2 build/libbearssl.a
# Reference vectors are checked in so tests don't need Python cryptography.
# Regenerate: python3 tests/gen_wifi_vectors.py wifi/native/test_vectors.h
cc -std=c11 -O2 -Wall -Wextra -Werror -Iwifi/native -I"$bear/inc" tests/test_wifi_native.c wifi/native/station.c wifi/native/rtl8821ce_dma.c "$bear/build/libbearssl.a" -o "$tmp/test_wifi_native"
"$tmp/test_wifi_native"
