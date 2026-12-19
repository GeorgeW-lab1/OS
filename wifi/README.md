# Realtek RTL8821CE / AzureWave AW-CB304NF

## Native RTOS++ development status

The physical PCIe card is still detected safely using **10EC:C821** or
**10EC:B821**. The production kernel **does not yet enable bus mastering or
radio transmission on this device**: there is no registered board-specific
RF bootstrap. The detected card is not reported as an online network interface.

The new freestanding native implementation in `native/` includes:

- `station.c`: passive single-channel beacon selection, open authentication
  and association, explicit open or WPA2-PSK/CCMP security, PBKDF2-HMAC-SHA1,
  PTK derivation, EAPOL four-way handshake, GTK AES key unwrap, group rekey,
  CCMP AES-CCM encryption/decryption, replay counters, and Ethernet/802.11
  LLC/SNAP conversion. No L2 data on a WPA2 connection before the controlled
  port is authorized.
- `rtl8821ce_dma.c`: Realtek 48-byte TX / 24-byte RX packet descriptors,
  16-byte TX / 8-byte RX buffer descriptors, coherent PCIe TX/RX queues,
  producer/consumer indexes, RX tag checking, bounded power sequencing,
  eFuse map reading/decoding, firmware image layout and reserved-page/DDMA
  loading with checksum, readiness and coexistence checks.
- `../kernel_parts/07d_wifi_bridge.h`: registered radio transport to station
  bridge; Ethernet frames feed the existing RTOS++ IPv4 stack, so DHCP, ARP,
  DNS, TCP and HTTP/TLS need no protocol changes. A native interface becomes
  linked only after actual authorization. `wifi_native_bind` is the integration
  entry point; `wifi_native_join` supports a binary PMK. No mock radio is
  registered in the production kernel.

### What remains before physical operation

1. Implement PCIe function ownership, mapping, link/PHY parameters and a
   DMA-safe allocation/lifetime backend for this board. Run the staged native
   power/eFuse/firmware code on the actual card, validate hardware status and
   handle failures with proper power-down and quiescing.
2. Port the 8821C MAC queue/FIFO and H2C/C2H setup, RF/baseband/AGC and
   board-specific RFE table selection from the bundled rtw88 source. Apply
   calibrated per-board TX power; use actual PCIe eFuse values, not generic
   defaults. Implement RF channel programming, bandwidth, country/channel
   restrictions including DFS avoidance, antenna/BT coexistence and IQK.
3. Configure MAC address, BSSID filters, security/raw MPDU mode, AID, peer
   MACID, basic rate, automatic ACK/retry and firmware media status and
   power-save. Register `wifi_native_bind` only after physical RX/TX works.
   The DMA start function only **permits** frame transfer after the caller
   has completed these actions; it does not perform them.
4. Implement a protected, non-echo WPA2 credential UI. Do not type a
   password/PMK into the current terminal or save it in source files.
5. Validate on the actual AzureWave AW-CB304NF, then test association,
   WPA2, DHCP, DNS, HTTPS and link-loss recovery.

Current station scope: one fixed permitted channel, legacy 20 MHz data,
one infrastructure BSSID, visible SSID, open or WPA2-PSK/AES-CCMP; no WPA3/
SAE, enterprise authentication, PMF-required network, roaming, aggregation,
fragmentation, power-save, or seamless pairwise rekey. GTK rekey code is
present but not tested with a live AP. No scanning across channels yet.
The driver-facing C API is provided for development. The terminal
`wifi` reports status and `wifi probe` rescans; `wifi join-open <channel>
<SSID>` is explicitly limited to open networks and refuses to proceed
until a board backend is registered. It does not silently downgrade WPA2.

### Verification

Run `sh tests/run_wifi_native.sh` from the OS root. Host tests exercise
independently generated SHA1/PBKDF2, PTK, signed M2/M3/M4, exact CCMP
TX ciphertext and RX unicast/group MPDUs, forged MIC rejection, replay
prevention, no key reinstall on M3 replay, open association, Ethernet
frame conversion and link timeout. Mock PCIe MMIO exercises TX queue full/
wrap, RX tag mismatch, firmware layout and chunk download, and eFuse map
decode. These tests **do not** establish hardware functionality or Wi-Fi
compliance. Physical wireless association and web browsing on RTL8821CE
remain unverified and disabled. The existing wired and host-assisted paths
remain available.

## Working network path using the actual adapter on a host

For Linux hosts, the upstream `rtw88_8821ce` driver supports this PCI device;
Linux supplies its 802.11 stack. Most modern distributions already ship
the module. Check before installing or changing drivers:

```sh
lspci -nnk -d 10ec:c821
lspci -nnk -d 10ec:b821
modinfo rtw88_8821ce
ip link
```

If the driver exists but is not loaded, load it on the **Linux host**:

```sh
sudo modprobe rtw88_8821ce
```

If the firmware is missing, prefer your distribution's Realtek/linux-firmware
package. The unmodified, redistributable `firmware/rtw88/rtw8821c_fw.bin` and
its license are included as an offline resource. If and only if the firmware
is missing, a Linux administrator can install it:

```sh
sudo install -D -m 0644 firmware/rtw88/rtw8821c_fw.bin /lib/firmware/rtw88/rtw8821c_fw.bin
```

Reconnect through the host's normal network manager. Do not disable Secure Boot
or install untrusted signing keys. The driver archive is a separate Linux-only
source reference/fallback, not a part of the RTOS kernel build. It is based on
the lwfinger rtw88 backport; use an appropriate distribution-supported kernel
module first. The bundled signing keys were intentionally removed. Source and
firmware licenses are included; other chipset firmware is omitted.

Once the host is connected via the Realtek card, run RTOS++ with QEMU user-mode
networking and emulated e1000:

```sh
# From the RTOS++ root after building main.iso and disk.img
sh wifi/run_via_host_wifi.sh
```

On Windows, connect to your Wi-Fi normally using the installed AzureWave /
Realtek Windows driver, and launch `wifi/run_via_host_wifi.cmd` with QEMU
installed and on PATH. The host network route then carries the guest TCP
traffic; the guest sees virtual Ethernet, not the physical RTL8821CE.
This does not require exposing the hardware to a guest or changing host
network settings.

In RTOS++ run `ifconfig`, `dhcp` if necessary, and `web`. Native `wifi`
will not see the physical card in this configuration; that is expected.
The TLS connection is performed inside RTOS++, through the emulated Ethernet.

## Sources

- Linux wireless driver documentation:
  https://wireless.docs.kernel.org/en/latest/en/users/drivers/rtl819x.html
- Linux RTL8821CE PCI binding:
  https://github.com/torvalds/linux/blob/master/drivers/net/wireless/realtek/rtw88/rtw8821ce.c
- Separate source/firmware provenance: `SOURCES.txt`.
