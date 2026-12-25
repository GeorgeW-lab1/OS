#!/bin/sh
# Does not configure or alter the host's Wi-Fi. Connect with host tools first.
set -eu
cd "$(dirname "$0")/.."
for f in main.iso disk.img; do
    [ -f "$f" ] || { echo "Missing $f. Build the updated RTOS++ first (make)."; exit 1; }
done
command -v qemu-system-i386 >/dev/null || { echo "Install QEMU first."; exit 1; }
echo "Host must already be online. RTOS++ sees an emulated Intel e1000."
echo "In RTOS++: open Wi-Fi Settings, Renew DHCP, Test HTTPS, Open Browser."
exec qemu-system-i386 -M q35 -cpu max -rtc base=utc -m 2048M -vga std \
    -drive id=cd0,file=main.iso,format=raw,if=none,media=cdrom \
    -drive id=disk0,file=disk.img,format=raw,if=none \
    -device ahci,id=ahci -device ide-cd,drive=cd0,bus=ahci.0 \
    -device ide-hd,drive=disk0,bus=ahci.1 -nic user,model=e1000 -boot d
