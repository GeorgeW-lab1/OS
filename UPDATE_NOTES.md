# Wi-Fi settings / browser network update

- New desktop Wi-Fi Settings window, reachable via right-click or
  `wifi settings`, with real link/IP/mask/gateway/DNS state, Renew DHCP,
  Test HTTPS (Google certificate-verified GET) and Open Browser.
- Settings jobs and browser jobs serialize access to the same network
  worker. DHCP is armed before packet send; responses are validated;
  link loss removes stale network config, browser retries DHCP when
  a connected link has no address, and fabricated static fallback removed.
- Browser explains link/address/route failures. Prior JavaScript/HTTPS
  browser update preserved. Cookie support is not changed in this update.
- 32-bit kernel translation unit compiled with minimal standard-header
  shims, browser ELF rebuilt, host unit tests and mocked Wi-Fi suite
  passed. Full boot/link, live Google and physical RTL8821CE radio
  remain unverified. No native board backend is fabricated.

---

# Browser JavaScript / Google HTTPS update

- New freestanding bounded inline JavaScript interpreter, JavaScript demo
  page, single-field GET form controls, Google link and direct search field.
- HTTP/1.1 GET, authenticated HTTP framing in BearSSL client, larger raw
  response buffer and URL storage. Existing TLS verification remains enabled.
- Fresh i386 browser ELF in `prebuilt/web` and `build/web`. Rebuild kernel
  and disk image from sources before testing; obsolete ISO/ELF removed.
- Host URL/JavaScript/form tests and host-native TLS fixture passed;
  freestanding i386 TLS library and browser ELF built. Full OS boot, disk
  refresh and live Google website not verified. Native fixture used because
  direct i386 execution and the required system emulator are unavailable.
- Full modern JavaScript, DOM, external scripts, CSS, cookies, Google login
  and guaranteed live Google compatibility are outside this update.
  See `WEB.md` for instructions and exact limitations.

---

# Native RTL8821CE development update

The original TLS and 512,000-byte editor improvements are retained.
Added a native WPA2 station/CCMP data path, chipset DMA/firmware/power/eFuse
modules, and a kernel network bridge. See `wifi/README.md` for support limits,
tests, and the board bring-up checklist.

**Not a completed physical radio driver.** The board-specific PCIe
PHY/MAC/RF calibration, regulatory control, hardware peer/ACK configuration
and production backend registration are still missing. The production
kernel intentionally does not transmit on the card. No updated bootable
ISO or direct wireless browser test was produced.

New validation: native station and mocked DMA/firmware/eFuse tests passed;
freestanding 32-bit archive built; complete kernel translation unit
compiled with minimal freestanding C++ header shims. No full link/boot
or real card test. The prior update verification below is historical.

---

# RTOS++ HTTPS / RTL8821CE / 500 KiB editor update

## What changed

- Web browser: separate authenticated HTTPS operation in the guest ABI,
  port 443 by default, relative HTTPS links, secure redirect behavior,
  readable TLS errors, vendored freestanding BearSSL 0.6 with CA trust store.
- Kernel: TLS TCP streaming callbacks, bounded UTC CMOS clock sampling,
  hardware entropy from RDRAND, no certificate bypass.
- Wi-Fi: Realtek 10EC:C821/10EC:B821 PCI detection, `wifi [probe]` and
  `ifconfig` reporting. Linux-only upstream rtw88 source and firmware plus
  Linux/Windows QEMU launchers for host-assisted Wi-Fi. At that earlier update, native 802.11 operation was not implemented.
- Text editor: active editf.c buffer changed from 8,191 usable bytes to
  exactly 512,000 usable bytes; the last allowed byte can be inserted, opened,
  and saved. Uses a gap buffer, cursor position cache, and viewport row cache.
  The old generic static GUI textarea is not the active editor and is unchanged.
- Fresh TCC guest binaries in prebuilt/. The old top-level ISO and kernel ELF
  were removed rather than presented as updated outputs.

## Verification performed

| Check | Result |
|---|---|
| Freestanding BearSSL + TLS wrapper i386 static archive | Built successfully |
| Full kernel.cpp translation unit | Compiled as a 32-bit object (minimal freestanding C++ header shims used because host multilib headers missing); not fully linked |
| Web and editf guest source | GCC and bundled i386 TCC compilation; i386 ELF link |
| Editor host tests | Full 512,000-byte limit, save/open round trip, oversized rejection, 6,000 randomized edits and navigation, cursor/viewport invariants passed |
| Editor ELF load memory | 0xBFFFC (~768 KiB) plus kernel slot heap/reservation, below the 6 MiB loader limit |
| Browser URL tests | Correct HTTP/HTTPS ports, custom and invalid ports, relative HTTPS links passed |
| PCI probe | Mock PCI tests for both supported IDs, absent card, multifunction device, bus beyond 31, revision/subsystem/BARs, and rescan passed |
| TLS software fixture (i386, via QEMU user emulator) | Trusted server and SNI passed; wrong hostname, untrusted CA, expired/not-yet-valid certs, invalid clock/missing entropy, TLS 1.3-only, raw TCP EOF rejected; bounded large response passed |
| Full bootable ISO, kernel→NIC→live website, physical RTL8821CE, real FAT32 editor interaction | Not tested; full OS toolchain/GRUB/system emulator and physical hardware not available |

Tests use local temporary CA credentials only, never the production trust
store or user data. TLS fixture executes the same i386 BearSSL archive using
the Linux test harness, not the bare-metal NIC. Editor save/open tests simulate
the FAT32 mailbox I/O. To rerun on Linux, use `sh tests/run_updates.sh`; if the
host cannot directly execute i386, install qemu-user and invoke
`I386_RUNNER=qemu-i386 sh tests/run_updates.sh`.

Build the complete OS with the README prerequisites and `make clean && make`.
For the physical Realtek card, read wifi/README.md first. No claim is made that
the card can connect directly inside RTOS++ yet.
