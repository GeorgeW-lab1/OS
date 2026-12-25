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

## Boot RAM disk (source tree and compiled programs)

The standard GRUB boot entries load `iso/boot/ramdisk.img` as a Multiboot
module. RTOS++ mounts this writable 128 MiB FAT32 RAM disk as the default
volume, without requiring an AHCI hard disk. Use at least 512 MiB of VM
memory (the existing QEMU configuration recommends 2 GiB).

Build the full boot ISO with the normal `make` or `make iso` commands, or
regenerate the image alone with `make ramdisk`. Python 3, the installed
i386-TCC toolchain and GNU ld are sufficient for the RAM disk itself;
the ISO still requires the normal GRUB/xorriso build dependencies.
The image is regenerated from current sources and newly linked guest ELFs
on each build. The source ZIP deliberately excludes the generated image: Make constructs it at build time.

Inside RTOS++:

| Command | Purpose |
|---|---|
| `ls` | Browse the RAM disk root |
| `cd /src` | Browse all current project sources, including kernel, TLS, Wi-Fi, Bochs, TCC and BearSSL |
| `cat /src/kernel.cpp` | Read a source file |
| `edit /src/kernel.cpp` | Open a source in the editor |
| `cd /`, then `web` | Start the precompiled web browser |
| `cc web.c` | Recompile the guest browser using the root source and headers |
| `bochs /games/dice` | Launch an included compiled game |
| `select_disk` | List RAM and physical disks |
| `select_disk <port>` | Select an AHCI FAT32 volume |
| `ramdisk` or `select_disk ram` | Return to the RAM disk |

The File Explorer displays long FAT filenames and can navigate the source
tree. All 24 guest executables are installed at the root or under
`/games`; the original games sources and expanded Lynx sources are under
`/src`. `/manifest.txt` records file paths, sizes and SHA-256 digests.
The host kernel/driver build tools and intermediate objects are not guest
executables; their sources and build instructions are included instead.
Obsolete bundled snapshots, generated build caches and disk images are
excluded from the RAM disk to avoid duplicating the project.

RAM disk modifications are lost on reboot. Physical disks remain separate
and can be selected after stopping active guest/compiler tasks. To retain
an edit, copy it onto a physical FAT32 disk before rebooting, or integrate
it into the host project and rebuild the image. The
existing physical volume encryption and formatting are not enabled on
the preloaded RAM disk. Normal file reads, writes, deletions and
directory creation are allowed.


### Copy files between the RAM disk and an attached physical FAT32 disk

List available volumes using `select_disk`. Use the actual AHCI port
number in the path (these examples use port 1):

```
cp ram:/src/kernel.cpp disk1:/kernel.cpp
cp disk1:/kernel.cpp ram:/kernel-copy.cpp
cp ram:/web disk1:/
cp disk1:/notes.txt ram:/src/
```

`disk:/` is shorthand for the selected physical drive or the only detected
SATA hard disk. If several drives are present, always specify the port
number. `ramdisk:/` is also accepted. An unqualified path refers to the
current disk and directory. A destination directory keeps the source
filename; specify a new filename to rename a copy. Existing destination
files are not overwritten by volume-qualified copies, and the active volume
and shell directory are restored unchanged. Files are copied in bounded
cluster-sized chunks rather than loading an entire file into the heap.
The original file remains intact. Recursive directory copies are not
supported. Protected/encrypted physical volumes are not supported by the
cross-volume transfer path. Stop running guest/compiler tasks and close
editors before switching or transferring files.

File Explorer also supports volume-aware Copy and Paste: right-click a file
and choose Copy, use `select_disk` to change volumes, then right-click an
empty area or a folder in the destination Explorer and choose Paste Here
or Paste Into Folder. Right-click the desktop and choose Paste to copy into
the selected disk's root. The clipboard retains its original volume.
