#pragma once
// RTL8821CE PCIe discovery and diagnostic front-end.
// Native station and DMA modules live under wifi/native; RF board initialization remains pending.
// Do not enable DMA, reset the radio, or treat this device as RTL8139.
struct Rtl8821ceProbe {
    bool present;
    uint16_t bus;
    uint8_t device, function, revision;
    uint16_t device_id, subsystem_vendor, subsystem_id;
    uint32_t bar0, bar1;
};
static Rtl8821ceProbe g_wifi;
static bool rtl8821ce_matches(uint32_t id) {
    return id == 0xC82110ECu || id == 0xB82110ECu;
}
static void rtl8821ce_probe() {
    g_wifi = {};
    // Scan independently of the Ethernet scan (which stops at its first NIC).
    for (unsigned bus = 0; bus < 256; ++bus) {
        for (unsigned dev = 0; dev < 32; ++dev) {
            uint32_t first = pci_read_config_dword(bus, dev, 0, 0);
            if ((first & 0xFFFFu) == 0xFFFFu) continue;
            unsigned n = (pci_read_config_dword(bus, dev, 0, 0x0C) & 0x00800000u) ? 8 : 1;
            for (unsigned fn = 0; fn < n; ++fn) {
                uint32_t id = fn ? pci_read_config_dword(bus, dev, fn, 0) : first;
                if (!rtl8821ce_matches(id)) continue;
                uint32_t ss = pci_read_config_dword(bus, dev, fn, 0x2C);
                g_wifi.present = true;
                g_wifi.bus = bus; g_wifi.device = dev; g_wifi.function = fn;
                g_wifi.device_id = id >> 16;
                g_wifi.revision = pci_read_config_dword(bus, dev, fn, 0x08) & 0xFF;
                g_wifi.subsystem_vendor = ss & 0xFFFF;
                g_wifi.subsystem_id = ss >> 16;
                g_wifi.bar0 = pci_read_config_dword(bus, dev, fn, 0x10);
                g_wifi.bar1 = pci_read_config_dword(bus, dev, fn, 0x14);
                return;
            }
        }
    }
}
