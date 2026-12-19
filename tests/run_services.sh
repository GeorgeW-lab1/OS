#!/bin/sh
set -eu
cd "$(dirname "$0")/.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
g++ -std=c++17 -O2 -Wall -Wextra tests/test_services.cpp -o "$tmp/scheduler"
"$tmp/scheduler"
g++ -std=c++17 -O2 -Wall -Wextra tests/test_pid_format.cpp -o "$tmp/pid"
"$tmp/pid"
g++ -m32 -O2 -ffreestanding -fno-pie -fno-pic -no-pie -nostdlib -static -fno-exceptions -fno-rtti -fno-stack-protector -fno-builtin tests/test_service_fibers.cpp services/context_switch.S setjmp.S -o "$tmp/fibers"
if command -v qemu-i386 >/dev/null 2>&1; then
    qemu-i386 "$tmp/fibers"
    echo "i386 service fibers: checkpoint, independent stacks, subordinate fault boundary PASS"
else
    set +e
    "$tmp/fibers"
    rc=$?
    set -e
    if [ "$rc" = 126 ] || [ "$rc" = 127 ]; then
        echo "i386 service fibers: object/link PASS; native execution unavailable (install qemu-user to run)"
    elif [ "$rc" = 0 ]; then
        echo "i386 service fibers: checkpoint, independent stacks, subordinate fault boundary PASS"
    else
        echo "fiber test failed: $rc"; exit "$rc"
    fi
fi
mkdir -p "$tmp/bochs"
tar -xzf bochs-2.0-src.tar.gz --strip-components=2 -C "$tmp/bochs"
python3 patch-bochs-services.py "$tmp/bochs"
python3 patch-bochs-services.py "$tmp/bochs"
grep -q RTOS_SUBORDINATE_HLT "$tmp/bochs/cpu/proc_ctrl.cc"
grep -q RTOS_SUBORDINATE_HLT "$tmp/bochs/cpu/cpu.cc"
grep -q RTOS_SUBORDINATE_BUDGET "$tmp/bochs/cpu/cpu.cc"
echo "Bochs 2.0 source patch: application / idempotence PASS"
