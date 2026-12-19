/* SPDX-License-Identifier: BSD-3-Clause
 * Register/descriptor formats based on rtw88 PCI, MAC and TX driver
 * Copyright(c) 2018-2019 Realtek Corporation; see wifi/LICENSE-rtw88-BSD.txt.
 * RTOS++ implementation uses coherent polled DMA without Linux dependencies.
 */
#include "rtl8821ce_dma.h"
#include <string.h>
#define B(n) (1u<<(n))
enum { BCN, H2C, MGMT, BK, BE, VI, VO, HI };
static const unsigned base[8]={0x308,0x1320,0x310,0x330,0x328,0x320,0x318,0x340};
static const unsigned count[8]={0,0x1328,0x380,0x38a,0x388,0x386,0x384,0x38c};
static const unsigned idx[8]={0,0x132c,0x3b0,0x3ac,0x3a8,0x3a4,0x3a0,0x3b8};
#define N RTL8821CE_RING
#define RXBD 0x338
#define RXNUM 0x382
#define RXIDX 0x3b4
#define RXSTRIDE 11520u
#define R8(r) d->io.r8(d->io.arg,(r))
#define R16(r) d->io.r16(d->io.arg,(r))
#define R32(r) d->io.r32(d->io.arg,(r))
#define W8(r,v) d->io.w8(d->io.arg,(r),(v))
#define W16(r,v) d->io.w16(d->io.arg,(r),(v))
#define W32(r,v) d->io.w32(d->io.arg,(r),(v))
#define FENCE() d->io.barrier(d->io.arg)
static unsigned get16(const uint8_t *p){return p[0]|((unsigned)p[1]<<8);}
static uint32_t get32(const uint8_t *p){return get16(p)|((uint32_t)get16(p+2)<<16);}
static void put32(uint8_t *p,uint32_t x){for(unsigned i=0;i<4;i++)p[i]=x>>(i*8);}
static void *alloc(struct rtl8821ce_dma *d,size_t n,unsigned alignment,uint32_t *bus){
    void *p=d->io.alloc(d->io.arg,n,alignment,bus);
    if(!p||!*bus||(*bus&(alignment-1))||((uintptr_t)p&(alignment-1))||n-1>0xffffffffu-*bus)return 0;
    memset(p,0,n);return p;
}
int rtl8821ce_dma_allocate(struct rtl8821ce_dma *d,const struct rtl8821ce_io *io){
    if(!d||!io||!io->r8||!io->r16||!io->r32||!io->w8||!io->w16||!io->w32||!io->alloc||!io->barrier||!io->delay_us)return 0;
    memset(d,0,sizeof *d);d->io=*io;
    for(unsigned q=0;q<8;q++){
        unsigned n=q==BCN?1:N;
        size_t stride=q==BCN?4160:RTL8821CE_TX_BYTES;
        d->tx[q].bd=alloc(d,n*16,256,&d->tx[q].bd_bus);
        d->tx[q].buf=alloc(d,n*stride,64,&d->tx[q].buf_bus);
        if(!d->tx[q].bd||!d->tx[q].buf)return 0;
    }
    d->rx=alloc(d,N*8,256,&d->rx_bus);
    d->rxbuf=alloc(d,N*RXSTRIDE,64,&d->rxbuf_bus);
    return d->rx&&d->rxbuf;
}
static void reset_rx(struct rtl8821ce_dma *d,unsigned i){
    d->rx[i].size=RTL8821CE_RX_BYTES;d->rx[i].pages=0;d->rx[i].bus=d->rxbuf_bus+i*RXSTRIDE;
}
int rtl8821ce_dma_program(struct rtl8821ce_dma *d){
    if(!d||!d->rx||!d->rxbuf)return 0;
    for(unsigned q=0;q<8;q++)if(!d->tx[q].bd||!d->tx[q].buf)return 0;
    d->programmed=0;d->rf_ready=0;
    W32(0xb0,0);W32(0xb8,0);W32(0x10b8,0);
    W8(0x303,R8(0x303)|0xf7);
    for(unsigned q=0;q<8;q++){
        d->tx[q].wp=0;memset(d->tx[q].bd,0,(q==BCN?1:N)*16);
        if(count[q])W16(count[q],N);
        W32(base[q],d->tx[q].bd_bus);
    }
    for(unsigned i=0;i<N;i++)reset_rx(d,i);
    W16(RXNUM,N);W32(RXBD,d->rx_bus);FENCE();
    W32(0x39c,0xffffffffu);W32(0x1330,R32(0x1330)|B(8)|B(16));
    W32(0x300,R32(0x300)|B(20)|B(15));
    d->rp=d->tag=0;d->programmed=1;return 1;
}
void rtl8821ce_dma_disable_tx(struct rtl8821ce_dma *d){d->rf_ready=0;}
int rtl8821ce_dma_start_frames(struct rtl8821ce_dma *d,unsigned channel,unsigned macid,unsigned fcs){
    if(!d->programmed||!channel||channel>196||macid>127||fcs>1)return 0;
    d->channel=channel;d->macid=macid;d->rx_has_fcs=fcs;d->rf_ready=1;return 1;
}
static void make_txdesc(uint8_t *p,unsigned l,unsigned qsel,unsigned rate,unsigned rid,unsigned macid,unsigned seq,int bmc,int reserved){
    memset(p,0,48);
    put32(p,l|(48u<<16)|B(26)|(bmc?B(24):0)|(reserved?B(31):0));
    put32(p+4,macid|(qsel<<8)|(rid<<16)); /* software CCMP: SEC_TYPE = 0 */
    put32(p+12,B(8)|B(10)); /* fixed legacy rate, no aggregation/fallback */
    put32(p+16,rate);
    if(reserved)put32(p+32,B(15));
    put32(p+36,seq<<12);
    /* PCIe upstream doesn't require USB/SDIO descriptor checksum. */
}
static void bd_tx(struct rtl8821ce_queue *q,unsigned i,uint32_t bus,unsigned n,int beacon){
    struct rtl8821ce_bd *b=q->bd+2*i;
    b[0].size=48;b[0].pages=(uint16_t)((48+n+127)/128)|(beacon?0x8000:0);b[0].bus=bus;
    b[1].size=n;b[1].pages=0;b[1].bus=bus+48;
}
int rtl8821ce_dma_tx(struct rtl8821ce_dma *d,const uint8_t *f,size_t n){
    if(!d||!d->rf_ready||!d->programmed||!f||n<24||n>RTL8821CE_TX_BYTES-48)return 0;
    unsigned type=f[0]&12;if(type!=0&&type!=8)return 0;
    unsigned q=type==0?MGMT:BE;
    struct rtl8821ce_queue *r=d->tx+q;
    unsigned hw=R16(idx[q]+2)&0xfffu,next=(r->wp+1)%N;
    if(hw>=N||next==hw)return 0;
    unsigned i=r->wp;uint8_t *p=r->buf+i*RTL8821CE_TX_BYTES;
    /* Conservative 6 Mbps OFDM (5 GHz) / 1 Mbps CCK (2.4 GHz).
       Board/peer config must ensure selected basic rate is supported. */
    unsigned rate=d->channel<=14?0:4,rid=d->channel<=14?8:7;
    make_txdesc(p,(unsigned)n,type==0?18:0,rate,rid,d->macid,get16(f+22)>>4,f[4]&1,0);
    memcpy(p+48,f,n);bd_tx(r,i,r->buf_bus+i*RTL8821CE_TX_BYTES,(unsigned)n,0);
    FENCE();r->wp=next;W16(idx[q],next);return 1;
}
unsigned rtl8821ce_dma_poll(struct rtl8821ce_dma *d,unsigned budget,void (*rx)(void *,const uint8_t *,size_t),void *arg){
    if(!d||!d->programmed||!d->rf_ready||!rx)return 0;
    unsigned hw=(R32(RXIDX)>>16)&0xfff;
    if(hw>=N){d->bad_rx++;rtl8821ce_dma_disable_tx(d);return 0;}
    unsigned done=0;
    while(d->rp!=hw&&done<budget){
        unsigned i=d->rp;FENCE();
        /* RX tag indicates completed device-to-host transfer. Stop rather
           than release an unexpectedly incomplete DMA buffer. */
        /* Coherent DMA memory is modified asynchronously by the device. */
        unsigned tag=((volatile struct rtl8821ce_bd *)d->rx)[i].pages;
        if(tag!=d->tag){d->tag_errors++;rtl8821ce_dma_disable_tx(d);break;}
        const uint8_t *p=d->rxbuf+i*RXSTRIDE;
        uint32_t w0=get32(p),w2=get32(p+8);
        unsigned len=w0&0x3fff,off=24+((w0>>16)&15)*8+((w0>>24)&3);
        if(!(w0&(B(14)|B(15)))&&!(w2&B(28))&&len>=24&&off+len<=RTL8821CE_RX_BYTES){
            if(d->rx_has_fcs&&len>=28)len-=4;
            if(len<=4096&&(!((w0>>20)&7)||(w0&B(27))))rx(arg,p+off,len);
            else d->bad_rx++;
        }else d->bad_rx++;
        reset_rx(d,i);d->tag=(d->tag+1)%8192;d->rp=(i+1)%N;done++;
    }
    FENCE();W16(RXIDX,d->rp);return done;
}
int rtl8821ce_fw_layout(const uint8_t *f,size_t n,struct rtl8821ce_fw_section s[3]){
    if(!f||!s||n<64||get16(f)!=0x8821)return 0;
    uint32_t lens[3]={get32(f+36),get32(f+48),(f[24]&16)?get32(f+52):0};
    uint32_t addr[3]={get32(f+32)&0x7fffffff,get32(f+60)&0x7fffffff,get32(f+56)&0x7fffffff};
    /* 8821C firmware destinations must be inside its internal memory windows. */
    if(!lens[0]||!lens[1]||addr[0]!=0x200000||addr[1]!=0x30000||(lens[2]&&addr[2]!=0x100000))return 0;
    size_t off=64;
    for(unsigned i=0;i<3;i++){
        if(!lens[i]){s[i].address=addr[i];s[i].offset=off;s[i].length=0;continue;}
        if(lens[i]>0x40000||n-off<8||lens[i]>n-off-8)return 0;
        size_t l=(size_t)lens[i]+8;
        s[i].address=addr[i];s[i].offset=off;s[i].length=l;off+=l;
    }
    return off==n;
}
static int wait32(struct rtl8821ce_dma *d,unsigned reg,uint32_t mask,uint32_t target){
    for(unsigned i=0;i<2000;i++){if((R32(reg)&mask)==target)return 1;d->io.delay_us(d->io.arg,50);}
    return 0;
}
/* Write a reserved TX FIFO page via beacon DMA, not over the air. */
static int stage_page(struct rtl8821ce_dma *d,const uint8_t *p,unsigned n,unsigned reserved){
    struct rtl8821ce_queue *q=d->tx+BCN;
    uint8_t cr=R8(0x101),txq=R8(0x422),bcn=R8(0x550);
    W16(0x204,0x8000);W8(0x101,cr|1);W8(0x550,(bcn&~8)|16);W8(0x422,txq&~B(6));
    make_txdesc(q->buf,n,16,0,8,0,0,0,1);memcpy(q->buf+48,p,n);
    bd_tx(q,0,q->buf_bus,n,1);FENCE();W8(0x383,R8(0x383)|16);
    int ok=wait32(d,0x204,0x8000,0x8000);
    W16(0x204,(reserved&0xfff)|0x8000);W8(0x550,bcn);W8(0x422,txq);W8(0x101,cr);
    return ok;
}
int rtl8821ce_fw_download(struct rtl8821ce_dma *d,const uint8_t *fw,size_t n,unsigned reserved){
    struct rtl8821ce_fw_section s[3];
    if(!d||!d->programmed||d->rf_ready||reserved>0xfff||!rtl8821ce_fw_layout(fw,n,s))return 0;
    /* Chip power/PCIe link prerequisites are outside this routine.
       Preserve LTE/BT coexistence register around WLAN CPU restart. */
    if(!wait32(d,0x1700,B(29),B(29)))return 0;
    W32(0x1700,0x800f0038u);
    if(!wait32(d,0x1700,B(29),B(29)))return 0;
    uint32_t coex=R32(0x1708);
    uint8_t pq=R8(0x10d),cr=R8(0x100),bcn=R8(0x550);
    uint16_t fifo=R16(0x230);uint32_t rqpn=R32(0x22c)|B(31);
    W8(0x003,R8(0x003)&~B(2));W8(0x01d,R8(0x01d)&~1);
    W8(0x10d,0xc0);W8(0x100,5);W32(0x1330,B(31));
    W16(0x230,0x200);W32(0x22c,rqpn);W8(0x550,(bcn&~8)|16);
    W8(0x1082,R8(0x1082)&~1);W8(0x009,R8(0x009)&~B(6));
    W8(0x1082,R8(0x1082)|1);W8(0x009,R8(0x009)|B(6));
    W16(0x80,(R16(0x80)&0x3800)|1);
    int ok=1;
    for(unsigned i=0;i<3&&ok;i++){
        if(!s[i].length)continue;
        if(!wait32(d,0x1208,B(31),0)){ok=0;break;}
        W32(0x1208,R32(0x1208)|B(25));
        for(size_t off=0;off<s[i].length;){
            unsigned l=(unsigned)(s[i].length-off);if(l>4096)l=4096;
            if(!stage_page(d,fw+s[i].offset+off,l,reserved)||!wait32(d,0x1208,B(31),0)){ok=0;break;}
            W32(0x1200,0x18780000+48);W32(0x1204,s[i].address+(uint32_t)off);
            W32(0x1208,B(31)|B(29)|(off?B(24):0)|l);
            if(!wait32(d,0x1208,B(31),0)){ok=0;break;}off+=l;
        }
        if(R32(0x1208)&B(27))ok=0;
        if(ok)W8(0x80,R8(0x80)|(s[i].address<0x200000?0x18:0x60));
    }
    W8(0x10d,pq);W8(0x100,cr);W32(0x1330,B(31));
    W16(0x230,fifo);W32(0x22c,rqpn);W8(0x550,bcn);
    W32(0x210,B(2));
    if(!ok||(R16(0x80)&0x50)!=0x50){d->programmed=0;return 0;}
    W16(0x80,(R16(0x80)|B(14))&~1);
    W8(0x01d,R8(0x01d)|1);W8(0x003,R8(0x003)|B(2));
    if(!wait32(d,0x1700,B(29),B(29)))ok=0;
    else {W32(0x1704,coex);W32(0x1700,0xc00f0038u);ok=wait32(d,0x1700,B(29),B(29));}
    if(ok)ok=wait32(d,0x80,0xcfff,0xc078);
    /* Firmware restart requires rings to be reprogrammed. If not ready,
       board code must power down and recover before trying again. */
    d->programmed=0;
    if(!ok){W8(0x003,R8(0x003)&~B(2));W8(0x01d,R8(0x01d)&~1);}
    return ok;
}
int rtl8821ce_efuse_decode(const uint8_t p[512],struct rtl8821ce_board_info *b){
    if(!p||!b)return 0;
    memset(b,0,sizeof *b);memset(b->logical,0xff,512);
    unsigned i=0;
    while(i<416){
        unsigned a=p[i++],blk,words;
        if(a==255)break;
        if((a&31)==15){
            if(i==416)return 0;
            unsigned h=p[i++];if(h==255)break;
            blk=((h&0xf0)>>1)|(a>>5);words=h&15;
        }else{blk=a>>4;words=a&15;}
        if(blk>=64)return 0;
        for(unsigned j=0;j<4;j++)if(!(words&B(j))){
            if(i+2>416)return 0;
            b->logical[blk*8+j*2]=p[i++];b->logical[blk*8+j*2+1]=p[i++];
        }
    }
    memcpy(b->mac,b->logical+0xd0,6);b->channel_plan=b->logical[0xb8];b->xtal=b->logical[0xb9];b->thermal=b->logical[0xba];
    b->rfe=b->logical[0xca]&31;memcpy(b->country,b->logical+0xcb,2);
    unsigned nonzero=0;for(unsigned k=0;k<6;k++)nonzero|=b->mac[k];
    return !(b->mac[0]&1)&&nonzero&&(b->rfe==0||b->rfe==2||b->rfe==4||b->rfe==6);
}
int rtl8821ce_efuse_read(const struct rtl8821ce_io *io,struct rtl8821ce_board_info *b){
    if(!io||!io->r32||!io->w32||!io->delay_us||!b)return 0;
    uint8_t p[512];void *a=io->arg;
    uint32_t old=io->r32(a,0x34);
    /* Select Wi-Fi bank, disable 2.5 V programming LDO. */
    io->w32(a,0x34,old&~(B(31)|B(8)|B(9)));
    uint32_t c=io->r32(a,0x30);int ok=1;
    for(unsigned i=0;i<416;i++){
        io->w32(a,0x30,(c&~(0x3ffffu|B(31)))|(i<<8));
        unsigned retry;
        for(retry=0;retry<2000;retry++){c=io->r32(a,0x30);if(c&B(31))break;io->delay_us(a,50);}
        if(retry==2000){ok=0;break;}p[i]=(uint8_t)c;
    }
    /* Leave programming voltage disabled; restore bank select only. */
    c=io->r32(a,0x34);io->w32(a,0x34,(c&~(B(8)|B(9)|B(31)))|(old&(B(8)|B(9))));
    memset(p+416,0xff,96);
    return ok&&rtl8821ce_efuse_decode(p,b);
}
/* RTL8821C power table restricted to PCIe (all silicon cuts). */
struct power_step{uint16_t reg;uint8_t mask,value,poll;};
static const struct power_step on_steps[]={
    {0x0005,0x98,0,0},{0x0300,0xff,0,0},{0x0301,0xff,0,0},
    {0x0005,0x1c,0,0},{0x0075,1,1,0},{0x0006,2,2,1},
    {0x0075,1,0,0},{0x0006,1,1,0},{0x0005,0x80,0,0},
    {0x0005,0x18,0,0},{0x0005,1,1,0},{0x0005,1,0,1},
    {0x0020,8,8,0},{0x0074,0x20,0x20,0},{0x0022,2,0,0},
    {0x0062,0xe0,0xe0,0},{0x0061,0xe0,0,0},{0x007c,2,0,0}
};
static const struct power_step off_steps[]={
    {0x0093,8,0,0},{0x001f,0xff,0,0},{0x0049,2,0,0},
    {0x0006,1,1,0},{0x0002,2,0,0},{0x0005,2,2,0},{0x0005,2,0,1},
    {0x0067,0x20,0,0},{0x0005,4,4,0},{0x0081,0xc0,0,0},{0x0090,2,0,0}
};
static int power_valid(const struct rtl8821ce_io *io){return io&&io->r8&&io->r16&&io->r32&&io->w8&&io->w32&&io->delay_us;}
static int power_flow(const struct rtl8821ce_io *io,const struct power_step *s,unsigned n){
    void*a=io->arg;
    for(unsigned i=0;i<n;i++){
        if(!s[i].poll){uint8_t v=io->r8(a,s[i].reg);io->w8(a,s[i].reg,(v&~s[i].mask)|s[i].value);continue;}
        unsigned j;
        for(j=0;j<4000;j++){
            if((io->r8(a,s[i].reg)&s[i].mask)==s[i].value)break;
            if(j==1999){uint8_t v=io->r8(a,4);io->w8(a,4,v|8);io->w8(a,4,v&~8);}
            io->delay_us(a,50);
        }
        if(j==4000)return 0;
    }
    return 1;
}
static void pre_config(const struct rtl8821ce_io *io){
    void*a=io->arg;
    io->w8(a,0x1c,0);io->w32(a,0x74,io->r32(a,0x74)|B(8));
    io->w32(a,0x64,io->r32(a,0x64)|B(29)|B(28));io->w32(a,0x4c,io->r32(a,0x4c)&~(B(26)|B(25)));
    io->w32(a,0x40,io->r32(a,0x40)|B(2));io->w8(a,2,io->r8(a,2)&~3);
    io->w8(a,0x1f,io->r8(a,0x1f)&~7);io->w32(a,0xec,io->r32(a,0xec)&~(7u<<24));
}
int rtl8821ce_power_off(const struct rtl8821ce_io *io){
    if(!power_valid(io))return 0;
    void*a=io->arg;
    if(io->r16(a,0x80)==0xc078)io->w8(a,0x3d9,(io->r8(a,0x3d9)^0x80)&0x80);
    if(io->r8(a,0x100)==0xea)return 1;
    return power_flow(io,off_steps,sizeof off_steps/sizeof *off_steps);
}
int rtl8821ce_power_on_pre_rf(const struct rtl8821ce_io *io){
    if(!power_valid(io))return 0;
    void*a=io->arg;
    if(io->r8(a,0x100)==0xff)return 0;
    pre_config(io);
    if(io->r8(a,0x100)!=0xea){if(!rtl8821ce_power_off(io))return 0;pre_config(io);}
    if(!power_flow(io,on_steps,sizeof on_steps/sizeof *on_steps))return 0;
    io->w32(a,0x1080,io->r32(a,0x1080)|B(16)|B(8));io->w8(a,3,io->r8(a,3)|0xd8);
    io->w8(a,0x1103,(io->r8(a,0x1103)&0xf0)|0x0c);
    uint32_t c=io->r32(a,0x80);
    if(c&B(20)){io->w32(a,0x80,c&~B(20));io->w32(a,0x40,io->r32(a,0x40)&~B(19));}
    return 1;
}
