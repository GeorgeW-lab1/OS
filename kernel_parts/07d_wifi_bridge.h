#pragma once
// Native station integration: raw radio frames in, Ethernet frames out.
// The board initializer must call wifi_native_bind only after it has verified
// real MAC/PHY/firmware/calibration and a permitted working channel callback.
// NO mock is registered in the production kernel.
#include "../wifi/native/station.h"
#include "../wifi/native/rtl8821ce_dma.h"
static wifi_station g_wifi_station;
static bool g_wifi_backend_ready = false;
static void (*g_wifi_radio_poll)(void *) = nullptr;
static void *g_wifi_radio_arg = nullptr;
static uint64_t g_wifi_epoch = 0;
static void wifi_native_clear_ip();
static uint32_t wifi_native_ms() {
    return (uint32_t)((net_rdtsc()-g_wifi_epoch)/g_net_tsc_per_ms);
}
static void wifi_native_input(void*,const uint8_t* data,size_t len) {
    if(g_nic_type==NIC_RTL8821CE && g_wifi_station.state==WIFI_UP)
        net_input(data,(uint32_t)len);
}
// This is the integration point for a fully initialized board driver.
// A ready flag is never inferred from a detected PCI ID, firmware file, or
// a successful descriptor allocation.
bool wifi_native_bind(wifi_radio_ops ops,void* arg,
                                               void(*poll)(void*),const uint8_t mac[6]) {
    if(!poll||!ops.channel||!ops.tx||!ops.associated||!ops.random||!ops.disconnected||
       !mac||(mac[0]&1)||(!mac[0]&&!mac[1]&&!mac[2]&&!mac[3]&&!mac[4]&&!mac[5])||
       g_wifi_backend_ready) return false;
    ops.ethernet=wifi_native_input;
    wifi_station_init(&g_wifi_station,&ops,arg,mac);
    g_wifi_radio_arg=arg;g_wifi_radio_poll=poll;g_wifi_epoch=net_rdtsc();g_wifi_backend_ready=true;
    return true;
}
// Called by the bound radio poll callback with verified MPDUs without FCS.
void wifi_native_rx(const uint8_t* f,size_t n) {
    if(g_wifi_backend_ready&&g_nic_type==NIC_RTL8821CE)
        wifi_station_rx(&g_wifi_station,f,n,wifi_native_ms());
}
static bool wifi_native_link(){return g_wifi_backend_ready&&g_wifi_station.state==WIFI_UP;}
static void wifi_native_poll(){
    if(!g_wifi_backend_ready)return;
    wifi_state old=g_wifi_station.state;
    g_wifi_radio_poll(g_wifi_radio_arg);
    wifi_station_tick(&g_wifi_station,wifi_native_ms());
    if(old==WIFI_UP&&!wifi_native_link())wifi_native_clear_ip();
}
static bool wifi_native_send(const uint8_t* f,size_t n){
    return wifi_native_link()&&wifi_station_send(&g_wifi_station,f,n);
}

// WPA2 entry point for a future non-echo credential UI. Pass a binary PMK
// from protected volatile storage; do not put it in shell history.
bool wifi_native_join(const uint8_t *ssid,size_t len,unsigned channel,
                      enum wifi_security sec,const uint8_t pmk[32]) {
    if(!g_wifi_backend_ready||(g_nic_type!=NIC_NONE&&g_nic_type!=NIC_RTL8821CE))return false;
    if(!wifi_station_join(&g_wifi_station,ssid,len,channel,sec,pmk,wifi_native_ms()))return false;
    g_nic_type=NIC_RTL8821CE;
    const char label[]="Realtek RTL8821CE";
    net_cpy(g_nic_name,label,sizeof label);net_cpy(g_mac,g_wifi_station.mac,6);
    wifi_native_clear_ip();
    return true;
}
