#pragma once
// Included by 07b_network.h, after TCP and the network status codes.
#ifdef RTOS_ENABLE_TLS
#include "../tls/tls_client.h"
#include "../tls/hw_random.h"

static uint8_t tls_cmos(unsigned reg) {
    outb(0x70, (uint8_t)reg);
    return inb(0x71);
}
// Read two consistent UTC CMOS snapshots with a bounded wait; do not use
// the display clock's unbounded wait / simplified 12-hour conversion.
static bool tls_rtc_snapshot(uint8_t out[7]) {
    const unsigned regs[] = {0,2,4,7,8,9,0x0B};
    uint64_t until = net_deadline(100);
    while (tls_cmos(0x0A) & 0x80) if (net_expired(until)) return false;
    for (unsigned i = 0; i < 7; ++i) out[i] = tls_cmos(regs[i]);
    return !(tls_cmos(0x0A) & 0x80);
}
static bool tls_clock(uint32_t* days, uint32_t* seconds) {
    uint8_t a[7], b[7];
    if (!(tls_cmos(0x0D) & 0x80)) return false;
    for (unsigned tries = 0; tries < 8; ++tries) {
        if (!tls_rtc_snapshot(a) || !tls_rtc_snapshot(b) || !net_eq(a,b,7)) continue;
        bool pm = (a[2] & 0x80) != 0;
        bool mode24 = (a[6] & 2) != 0;
        if (mode24 && pm) return false;
        a[2] &= 0x7F;
        if (!(a[6] & 4)) {
            for (unsigned i=0; i<6; ++i) {
                if ((a[i]&15)>9 || (a[i]>>4)>9) return false;
                a[i] = (a[i]>>4)*10+(a[i]&15);
            }
        }
        if (!mode24) {
            if (a[2] < 1 || a[2] > 12) return false;
            a[2] = (a[2]%12) + (pm?12:0);
        }
        if (a[0]>59 || a[1]>59 || a[2]>23 || a[5]>99) return false;
        *days = tls_date_days(2000+a[5],a[4],a[3]);
        *seconds = a[2]*3600u+a[1]*60u+a[0];
        return *days != 0;
    }
    return false;
}
static void tls_zero_secret(void* p, unsigned n) {
    volatile uint8_t* a = (volatile uint8_t*)p;
    while (n--) *a++ = 0;
}
static uint8_t g_tls_tcp_buffer[32768];
struct NetTlsIo { uint64_t deadline; };
static int tls_tcp_read(void* opaque, unsigned char* dst, size_t len) {
    NetTlsIo* io=(NetTlsIo*)opaque;
    uint64_t idle=net_deadline(8000);
    while (!net_expired(io->deadline) && !net_expired(idle)) {
        net_poll();
        TcpSeg* s;
        while (tcp_peek(&s)) { tcp_process(*s); tcp_pop(); }
        if (g_tcp_rst || g_tcp_over) return -1;
        if (g_tcp_got) {
            unsigned n = len < g_tcp_got ? (unsigned)len : g_tcp_got;
            net_cpy(dst,g_tcp_out,n);
            g_tcp_got-=n;
            // Destination precedes source, so forward copies are safe.
            net_cpy(g_tcp_out,g_tcp_out+n,g_tcp_got);
            // Advertise the newly available space.
            tcp_send(TCP_ACK,g_snd_nxt,g_rcv_nxt,0,0,false);
            return (int)n;
        }
        if (g_tcp_fin) return -1; // raw TCP EOF is not a TLS close_notify
        net_pause();
    }
    return -1;
}
static int tls_tcp_write(void* opaque, const unsigned char* src, size_t len) {
    NetTlsIo* io=(NetTlsIo*)opaque;
    if (net_expired(io->deadline) || g_tcp_rst || g_tcp_over) return -1;
    // Limit to one MSS and the sender's negotiated/advertised receive window.
    while (!g_tcp_peer_win && !g_tcp_fin && !g_tcp_rst && !net_expired(io->deadline)) {
        net_poll();
        TcpSeg* s;
        while (tcp_peek(&s)) { tcp_process(*s); tcp_pop(); }
        net_pause();
    }
    if (!g_tcp_peer_win || g_tcp_rst || net_expired(io->deadline)) return -1;
    unsigned n = len < 1400 ? (unsigned)len : 1400u;
    if (n > g_tcp_peer_win) n = g_tcp_peer_win;
    return tcp_send_data(src,(uint16_t)n) ? (int)n : -1;
}
static int net_https_fetch(const char* host, uint32_t ip, uint16_t port,
                           const char* req, uint32_t req_len,
                           uint8_t* out, uint32_t cap, uint32_t* got, uint32_t* flags) {
    uint32_t days, seconds;
    uint32_t seed[TLS_HW_SEED_WORDS] = {};
    if (!tls_clock(&days,&seconds)) return TLS_ERR_CLOCK;
    if (tls_hw_random_seed(seed) == TLS_HW_RNG_NONE) return TLS_ERR_ENTROPY;
    g_tcp_stream=true;
    g_tcp_out=g_tls_tcp_buffer; g_tcp_cap=sizeof g_tls_tcp_buffer;
    if (!tcp_connect(ip,port)) {
        g_tcp_stream=false;
        tls_zero_secret(seed,sizeof seed);
        return KNET_ERR_CONNECT;
    }
    NetTlsIo io={net_deadline(30000)};
    int rc=tls_get(host,req,req_len,out,cap,got,flags,days,seconds,seed,sizeof seed,
                   tls_tcp_read,tls_tcp_write,&io);
    tls_zero_secret(seed,sizeof seed);
    tcp_close();
    g_tcp_stream=false;
    return rc;
}
#endif
