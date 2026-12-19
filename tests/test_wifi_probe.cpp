#include <stdint.h>
#include <stdio.h>
#include <assert.h>
static unsigned scenario;
static unsigned writes;
static uint32_t pci_read_config_dword(uint16_t b,uint8_t d,uint8_t f,uint8_t off) {
    if(scenario && b==42 && d==13) {
        // Multi-function device makes enumeration reach function 2.
        if(f==0 && off==0) return 0x111110EC;
        if(f==0 && off==0x0C) return 0x00800000;
        if(f==2) {
            if(off==0) return scenario==1?0xC82110EC:0xB82110EC;
            if(off==8) return 0x02800001;
            if(off==0x2C) return 0x30481A3B;
            if(off==0x10) return 0xDEAD0004;
            if(off==0x14) return 0;
        }
    }
    return 0xFFFFFFFFu;
}
#include "../kernel_parts/07c_rtl8821ce_probe.h"
int main() {
    scenario=0; rtl8821ce_probe(); assert(!g_wifi.present);
    scenario=1; rtl8821ce_probe();
    assert(g_wifi.present && g_wifi.bus==42 && g_wifi.device==13 && g_wifi.function==2);
    assert(g_wifi.device_id==0xC821 && g_wifi.revision==1 && g_wifi.subsystem_vendor==0x1A3B && g_wifi.subsystem_id==0x3048);
    assert(g_wifi.bar0==0xDEAD0004 && g_wifi.bar1==0);
    scenario=2; rtl8821ce_probe(); assert(g_wifi.present && g_wifi.device_id==0xB821);
    scenario=0; rtl8821ce_probe(); assert(!g_wifi.present && !g_wifi.device_id);
    assert(!writes);
    puts("PASS: absent, C821 and B821, multifunction, bus >31, subsystem/BAR/revision and rescan");
}
