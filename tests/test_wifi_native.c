#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "station.h"
#include "rtl8821ce_dma.h"
#include "test_vectors.h"
static const uint8_t mac[]={2,0x11,0x22,0x33,0x44,0x55},ap[]={2,0xaa,0xbb,0xcc,0xdd,0xee},ssid[]="rtos-test";
struct mock {unsigned tx,rx,assoc,disconnect;uint8_t last[2048],ethernet[1514];size_t len,ethlen;};
static int channel(void *a,unsigned c){(void)a;return c==6;}
static int transmit(void *a,const uint8_t *p,size_t n){struct mock *m=a;m->tx++;m->len=n;memcpy(m->last,p,n);return 1;}
static int random_bytes(void *a,uint8_t *p,size_t n){(void)a;for(size_t i=0;i<n;i++)p[i]=(uint8_t)i;return 1;}
static void ethernet(void *a,const uint8_t *p,size_t n){struct mock *m=a;m->rx++;m->ethlen=n;memcpy(m->ethernet,p,n);}
static int associated(void *a,const uint8_t *p,unsigned aid){struct mock *m=a;m->assoc++;return aid==1&&!memcmp(ap,p,6);}
static void disconnected(void *a){((struct mock*)a)->disconnect++;}
static void frame(uint8_t *f,int type){memset(f,0,256);f[0]=type;memcpy(f+4,mac,6);memcpy(f+10,ap,6);memcpy(f+16,ap,6);}
static void connect(struct wifi_station *s,struct mock *m,int secure){
    struct wifi_radio_ops ops={channel,transmit,random_bytes,ethernet,associated,disconnected};
    wifi_station_init(s,&ops,m,mac);assert(wifi_station_join(s,ssid,sizeof ssid-1,6,secure?WIFI_WPA2_PSK_CCMP:WIFI_OPEN,v_pmk,0));
    uint8_t f[256];frame(f,0x80);f[34]=1|(secure?16:0);unsigned n=36;
    f[n++]=0;f[n++]=sizeof ssid-1;memcpy(f+n,ssid,sizeof ssid-1);n+=sizeof ssid-1;
    f[n++]=1;f[n++]=2;f[n++]=0x82;f[n++]=0x84;f[n++]=3;f[n++]=1;f[n++]=6;
    if(secure){memcpy(f+n,v_rsn,sizeof v_rsn);n+=sizeof v_rsn;}
    wifi_station_rx(s,f,n,1);assert(s->state==WIFI_AUTH&&m->last[0]==0xb0);
    frame(f,0xb0);f[26]=2;wifi_station_rx(s,f,30,2);assert(s->state==WIFI_ASSOC&&m->last[0]==0);
    frame(f,0x10);f[28]=1;wifi_station_rx(s,f,30,3);
    assert(m->assoc==1&&s->state==(secure?WIFI_KEY1:WIFI_UP));
}
static void station_test(void){
    struct wifi_station s;struct mock m={0};uint8_t pmk[32];
    assert(wifi_pmk_from_passphrase("testpassword",12,ssid,sizeof ssid-1,pmk));
    assert(!memcmp(pmk,v_pmk,32));connect(&s,&m,1);
    uint8_t eth[42]={0};memset(eth,0xff,6);memcpy(eth+6,mac,6);eth[12]=8;eth[13]=6;
    assert(!wifi_station_send(&s,eth,sizeof eth));
    wifi_station_rx(&s,v_m1,sizeof v_m1,4);assert(s.state==WIFI_KEY3&&!memcmp(s.ptk,v_ptk,48));
    assert(m.len==32+sizeof v_m2&&!memcmp(m.last+32,v_m2,sizeof v_m2));
    uint8_t bad[sizeof v_m3];memcpy(bad,v_m3,sizeof bad);bad[32+81]^=1;
    wifi_station_rx(&s,bad,sizeof bad,5);assert(s.state==WIFI_KEY3&&!s.gtk_valid);
    wifi_station_rx(&s,v_m3,sizeof v_m3,6);assert(s.state==WIFI_UP&&s.gtk_valid&&!memcmp(s.gtk,v_gtk,16));
    assert(m.len==32+sizeof v_m4&&!memcmp(m.last+32,v_m4,sizeof v_m4));
    assert(wifi_station_send(&s,eth,sizeof eth));assert(m.last[1]==0x41&&s.tx_pn==1);
    assert(m.len==sizeof v_tx&&!memcmp(m.last,v_tx,sizeof v_tx));
    /* Pairwise and group encrypted reference data; duplicates rejected. */
    uint8_t invalid[sizeof v_data];memcpy(invalid,v_data,sizeof invalid);invalid[24]=10;
    wifi_station_rx(&s,invalid,sizeof invalid,7);assert(m.rx==0&&s.rx_pn[0]==0);
    wifi_station_rx(&s,v_data,sizeof v_data,7);assert(m.rx==1&&m.ethlen==42&&m.ethernet[12]==8&&m.ethernet[13]==6);
    for(unsigned i=0;i<28;i++)assert(m.ethernet[14+i]==i);
    wifi_station_rx(&s,v_data,sizeof v_data,8);assert(m.rx==1);
    wifi_station_rx(&s,v_group,sizeof v_group,9);assert(m.rx==2&&m.ethernet[0]==255);
    wifi_station_rx(&s,v_m3,sizeof v_m3,10);assert(s.tx_pn==1&&s.rx_pn[0]==3&&s.group_pn[0]==3);
    wifi_station_rx(&s,v_data,sizeof v_data,11);assert(m.rx==2);
    /* Plain data cannot cross a WPA2 controlled port. */
    uint8_t f[256];frame(f,0x08);f[1]=2;f[24]=0xaa;f[25]=0xaa;f[26]=3;f[30]=8;f[31]=6;
    wifi_station_rx(&s,f,60,12);assert(m.rx==2);
    wifi_station_tick(&s,11000);assert(s.state==WIFI_FAILED&&m.disconnect==1);
    memset(&m,0,sizeof m);connect(&s,&m,0);assert(wifi_station_send(&s,eth,sizeof eth));
    assert(m.len==60&&m.last[1]==1&&!memcmp(m.last+16,eth,6));
    wifi_station_rx(&s,f,60,5);assert(m.rx==1&&m.ethlen==42);
    puts("Native station: WPA2 PBKDF2, PTK, M2/M3/M4, independent CCMP pair/group RX, replay rejection, open association, Ethernet, link timeout passed.");
}
static uint8_t regs[0x2000];
static unsigned fw_chunks, emulate_fw;
static uint8_t r8(void*a,unsigned r){(void)a;return regs[r];}
static uint16_t r16(void*a,unsigned r){return r8(a,r)|(r8(a,r+1)<<8);}
static uint32_t r32(void*a,unsigned r){return r16(a,r)|((uint32_t)r16(a,r+2)<<16);}
static void w8(void*a,unsigned r,uint8_t x){(void)a;regs[r]=x;
    if(emulate_fw&&r==3&&(x&4)&&((regs[0x81]&0x40)!=0)){regs[0x80]=0x78;regs[0x81]=0xc0;}
}
static void w16(void*a,unsigned r,uint16_t x){w8(a,r,x);w8(a,r+1,x>>8);}
static void w32(void*a,unsigned r,uint32_t x){
    if(emulate_fw&&r==0x1208&&(x>>31)){fw_chunks++;x&=~(1u<<31);}
    if(emulate_fw&&r==0x1700)x|=1u<<29;
    w16(a,r,x);w16(a,r+2,x>>16);
}
static uint32_t next_bus=0x100000;static void *allocs[32];static int alloc_n;
static void *allocate(void*a,size_t n,unsigned align,uint32_t*b){(void)a;size_t nn=(n+align-1)&~(align-1);void*p=aligned_alloc(align,nn);next_bus=(next_bus+align-1)&~(align-1);*b=next_bus;next_bus+=nn;allocs[alloc_n++]=p;return p;}
static void fence(void*a){(void)a;}
static void delay(void*a,unsigned u){(void)a;(void)u;}
static void rx(void*a,const uint8_t*p,size_t n){unsigned *x=a;assert(n==sizeof v_data&&!memcmp(p,v_data,n));(*x)++;}
static void dma_test(void){
    struct rtl8821ce_dma d;struct rtl8821ce_io io={0,r8,r16,r32,w8,w16,w32,allocate,fence,delay};
    assert(rtl8821ce_dma_allocate(&d,&io));assert(!rtl8821ce_dma_tx(&d,v_data,sizeof v_data));
    assert(rtl8821ce_dma_program(&d));assert(r32(0,0x338)==d.rx_bus&&r16(0,0x382)==RTL8821CE_RING);
    assert(!rtl8821ce_dma_tx(&d,v_data,sizeof v_data));
    assert(rtl8821ce_dma_start_frames(&d,6,0,0));
    for(unsigned i=0;i<RTL8821CE_RING-1;i++)assert(rtl8821ce_dma_tx(&d,v_data,sizeof v_data));
    assert(!rtl8821ce_dma_tx(&d,v_data,sizeof v_data));assert(r16(0,0x3a8)==RTL8821CE_RING-1);
    w16(0,0x3aa,RTL8821CE_RING-1);assert(rtl8821ce_dma_tx(&d,v_data,sizeof v_data));assert(r16(0,0x3a8)==0);
    assert(d.tx[4].buf[2]==48&&d.tx[4].bd[1].size==sizeof v_data);
    unsigned calls=0;memcpy(d.rxbuf+24,v_data,sizeof v_data);
    d.rxbuf[0]=sizeof v_data;d.rx[0].pages=0;w32(0,0x3b4,1u<<16);
    assert(rtl8821ce_dma_poll(&d,4,rx,&calls)==1&&calls==1&&r16(0,0x3b4)==1);
    d.rx[1].pages=99;w32(0,0x3b4,2u<<16|1);
    assert(rtl8821ce_dma_poll(&d,4,rx,&calls)==0&&!d.rf_ready&&d.tag_errors==1);
    FILE*f=fopen("wifi/firmware/rtw88/rtw8821c_fw.bin","rb");assert(f);
    uint8_t*fw=malloc(150000);size_t n=fread(fw,1,150000,f);fclose(f);
    struct rtl8821ce_fw_section seg[3];assert(rtl8821ce_fw_layout(fw,n,seg));
    assert(seg[0].address==0x200000&&seg[1].address==0x30000&&seg[2].address==0x100000);
    assert(seg[2].offset+seg[2].length==n&&!rtl8821ce_fw_layout(fw,n-1,seg));
    assert(rtl8821ce_dma_program(&d));emulate_fw=1;w32(0,0x1700,1u<<29);
    assert(rtl8821ce_fw_download(&d,fw,n,0));assert(!d.programmed&&!d.rf_ready&&fw_chunks>30);
    emulate_fw=0;
    free(fw);for(int i=0;i<alloc_n;i++)free(allocs[i]);
    uint8_t efuse[512];memset(efuse,0xff,sizeof efuse);
    /* Extended block 26 (MAC at 0xd0), words 0-2; block 25 (RFE at 0xca), word 1. */
    efuse[0]=0x4f;efuse[1]=0x38;memcpy(efuse+2,mac,6);
    efuse[8]=0x2f;efuse[9]=0x3d;efuse[10]=2;efuse[11]='A';
    struct rtl8821ce_board_info board;
    assert(rtl8821ce_efuse_decode(efuse,&board)&&!memcmp(board.mac,mac,6)&&board.rfe==2);
    efuse[10]=0xff;assert(!rtl8821ce_efuse_decode(efuse,&board));
    puts("RTL8821CE: mock MMIO ring initialization, TX full/wrap, RX delivery/tag fault, firmware layout/mocked chunk download and eFuse decode passed.");
}
int main(void){station_test();dma_test();return 0;}
