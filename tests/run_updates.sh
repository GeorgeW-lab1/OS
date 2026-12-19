#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
gcc -O1 -fno-builtin -Wno-unused-function tests/test_editf.c -o "$tmp/test_editf"
"$tmp/test_editf"
gcc -O1 -fno-builtin -Wno-unused-function tests/test_web_urls.c -o "$tmp/test_web"
"$tmp/test_web"
g++ -std=c++17 -O2 tests/test_wifi_probe.cpp -o "$tmp/test_wifi"
"$tmp/test_wifi"
sh tests/run_wifi_native.sh
# On hosts that cannot execute i386 ELF directly: I386_RUNNER=qemu-i386
python3 tests/test_tls.py
