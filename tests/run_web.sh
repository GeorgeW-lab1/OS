#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
for t in test_web_urls test_web_js test_http_framing; do
    gcc -O2 -Wno-pointer-to-int-cast -ffunction-sections -fdata-sections -Wl,--gc-sections -o "$tmp/$t" "tests/$t.c"
    "$tmp/$t"
done
