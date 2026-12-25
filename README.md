a simple GUI interface OS with terminal windows, TCC compiler & bochs emulator.


CTRL-Q saves and exits text editor...


SATA port selection with 'disk_select'

guest programs require many '.h' files within the base directory for compiled programs to interface with the OS.

Ethernet: RTL8139, Intel e1000 and e1000e drivers with ARP/IPv4/ICMP/UDP/DHCP/DNS (shell: `ifconfig`, `dhcp`, `ping`, `nslookup`, `arp`).

HTTPS: TLS 1.2 in the kernel (BearSSL, verified certificates, SNI and hostname checking). See [tls/README.md](tls/README.md).

Wi-Fi: native PCI detection, 802.11 station/WPA2-PSK/CCMP, RTL8821CE descriptor/DMA and firmware-loading modules, plus the Ethernet/IP bridge. **Physical radio operation is still blocked by unfinished board-specific power/PHY/RF initialization and hardware validation.** See [wifi/README.md](wifi/README.md).

Text editor: 500 KiB (512,000 usable bytes) with a gap buffer and cached visible rows.

Background services: `taskmgr`, `tasks`, `bg`, `attach`, `pause`, `resume`,
`kill`, `ccrun`. See [SERVICES.md](SERVICES.md) for runtime design, smoke tests,
and verification limits.

TODO: RTL8821CE board-specific RF bring-up and physical validation, TLS 1.3,
and remaining host-kernel OOM/fault handling.

TODO: add full driver kit

# Build Instructions

## Prerequisites (one-time apt installs)

```bash
sudo apt update
sudo apt install make gcc g++ gcc-multilib g++-multilib \
    binutils binutils-multiarch grub-common grub-pc-bin \
    xorriso mtools qemu-system-x86 build-essential nasm \
    libncurses-dev bison flex git bc libssl-dev \
    xorg-dev libx11-dev
```

> **Note:** `binutils-multiarch` is required for `ld -m elf_i386` used by
> the TCC guest linker step.  TCC itself is built from source automatically
> (see below) — no `apt install tcc` needed.

---

## TCC: download and build (one-time, automatic)

TCC (Tiny C Compiler) is fetched from GitHub and built locally into
`tcc-local/`.  This gives you `i386-tcc` (cross-compiler targeting 32-bit
i386) and `libtcc.a` (for `tcc_tool`).

```bash
make setup-tcc        # downloads source, builds, installs into tcc-local/
```

To remove the local TCC build and start fresh:

```bash
make tcc-clean        # removes tcc-local/, tcc-src/, tcc-mob.tar.gz
```

---

## Full kernel build

```bash
make clean
make -j4
```

Run in QEMU:

```bash
qemu-system-i386 -M q35 -cpu max -rtc base=utc -m 2048M -vga std \
    -drive id=cd0,file=main.iso,format=raw,if=none,media=cdrom \
    -drive id=disk0,file=disk.img,format=raw,if=none \
    -device ahci,id=ahci \
    -device ide-cd,drive=cd0,bus=ahci.0 \
    -device ide-hd,drive=disk0,bus=ahci.1 \
    -nic user,model=e1000 \
    -boot d
```

`-nic user,model=...` accepts `e1000`, `e1000e` or `rtl8139`. In QEMU user-mode
networking the guest gets 10.0.2.15 by DHCP; `ping 10.0.2.2` tests the link.

## Wi-Fi and web browser

The desktop right-click menu now includes **Wi-Fi Settings** (terminal:
`wifi settings`). It uses the kernel network service for DHCP renewal and a
real HTTPS test to Google, and has an Open Browser button. On a Windows host
connected to Wi-Fi, launch `wifi\run_via_host_wifi.cmd` after building;
on Linux use `sh wifi/run_via_host_wifi.sh`. The host Wi-Fi supplies the
Internet route through QEMU's virtual e1000. Native RTL8821CE radio hardware
is still detection/driver development only. See [wifi/README.md](wifi/README.md).

## GUI applications

See [GUI_UPDATE.md](GUI_UPDATE.md). Right-click the desktop to launch the editor, browser or driver kit. `make webdisk` refreshes the applications on an existing disk. The GUI editor uses its toolbar for saving and quitting; the browser supports local HTML, HTTP, and certificate-verified TLS 1.2 HTTPS. Typing a hostname without a scheme defaults to HTTPS. Explicit HTTP remains available. The browser now includes a bounded inline JavaScript subset, a direct Google HTTPS link/search field and basic GET forms. See [WEB.md](WEB.md) for support limits and tests. Live Google compatibility has not been verified.


## Update package

This source release does not include the old, misleading top-level `main.iso`
or old `iso/boot/main.elf`. Rebuild both using the instructions above.
`prebuilt/web` and `prebuilt/editf` are fresh i386 TCC-compiled ELF guests;
`make webdisk` builds and installs them (and their headers) normally.
On an existing FAT32 image, you may copy just the two fresh programs with
`mcopy -o -i disk.img prebuilt/web prebuilt/editf ::/`. HTTPS also requires
the newly linked kernel; the editor's larger buffer does not require TLS.

See [UPDATE_NOTES.md](UPDATE_NOTES.md) for validation and remaining limitations.
