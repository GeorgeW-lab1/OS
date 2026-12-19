#include "station.h"
#include "bearssl.h"
#include <string.h>
#define BIT(n) (1u << (n))
#define TIMEOUT 5000u
static const uint8_t snap[6]={0xaa,0xaa,3,0,0,0};
static const uint8_t oui[3]={0,0x0f,0xac};
static const uint8_t rsn_psk[]={48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,2,0,0};
static uint16_t le16(const uint8_t *p){return p[0]|((uint16_t)p[1]<<8);}
static uint16_t be16(const uint8_t *p){return ((uint16_t)p[0]<<8)|p[1];}
static void putle(uint8_t *p,unsigned x){p[0]=x;p[1]=x>>8;}
static void putbe(uint8_t *p,unsigned x){p[0]=x>>8;p[1]=x;}
static int eq(const void *a,const void *b,size_t n){const uint8_t *x=a,*y=b;unsigned d=0;while(n--)d|=*x++^*y++;return d==0;}
static int cmp(const uint8_t *a,const uint8_t *b,size_t n){while(n--){if(*a!=*b)return *a<*b?-1:1;a++;b++;}return 0;}
static void cleanse(void *p,size_t n){volatile uint8_t *v=p;while(n--)*v++=0;}
static void hmac(const void *key,size_t kl,const void *in,size_t n,uint8_t out[20]){
    br_hmac_key_context k; br_hmac_context c;
    br_hmac_key_init(&k,&br_sha1_vtable,key,kl);br_hmac_init(&c,&k,0);
    br_hmac_update(&c,in,n);br_hmac_out(&c,out);
    cleanse(&k,sizeof k);cleanse(&c,sizeof c);
}
int wifi_pmk_from_passphrase(const char *p,size_t pn,const uint8_t *ssid,size_t sn,uint8_t pmk[32]){
    if(!p||!ssid||!pmk||pn<8||pn>63||!sn||sn>32)return 0;
    uint8_t salt[36],u[20],t[20];memcpy(salt,ssid,sn);
    for(unsigned block=1;block<=2;block++){
        memset(salt+sn,0,4);salt[sn+3]=block;
        hmac(p,pn,salt,sn+4,u);memcpy(t,u,20);
        for(unsigned i=1;i<4096;i++){hmac(p,pn,u,20,u);for(unsigned j=0;j<20;j++)t[j]^=u[j];}
        memcpy(pmk+(block-1)*20,t,block==1?20:12);
    }
    cleanse(u,sizeof u);cleanse(t,sizeof t);return 1;
}
static void derive_ptk(struct wifi_station *s){
    uint8_t b[100],hash[20];
    static const char label[]="Pairwise key expansion";
    unsigned n=sizeof label;memcpy(b,label,n);
    const uint8_t *lo=s->mac,*hi=s->ap;
    if(cmp(lo,hi,6)>0){lo=s->ap;hi=s->mac;}
    memcpy(b+n,lo,6);memcpy(b+n+6,hi,6);n+=12;
    lo=s->snonce;hi=s->anonce;if(cmp(lo,hi,32)>0){lo=s->anonce;hi=s->snonce;}
    memcpy(b+n,lo,32);memcpy(b+n+32,hi,32);n+=64;
    for(unsigned i=0;i<3;i++){b[n]=i;hmac(s->pmk,32,b,n+1,hash);memcpy(s->ptk+i*20,hash,i==2?8:20);}
    cleanse(b,sizeof b);cleanse(hash,sizeof hash);
}
/* RFC 3394 AES key unwrap. Caller validates KDEs after integrity check. */
static int unwrap(const uint8_t key[16],uint8_t *d,size_t *len){
    if(*len<24||(*len&7))return 0;
    unsigned n=(unsigned)(*len/8-1);uint8_t a[8],b[16],iv[16];
    br_aes_ct_cbcdec_keys c;br_aes_ct_cbcdec_init(&c,key,16);
    memcpy(a,d,8);memmove(d,d+8,n*8);
    for(int j=5;j>=0;j--)for(unsigned i=n;i;i--){
        unsigned t=n*(unsigned)j+i;memcpy(b,a,8);
        for(unsigned k=0;k<4;k++)b[7-k]^=(uint8_t)(t>>(8*k));
        memcpy(b+8,d+8*(i-1),8);memset(iv,0,16);
        br_aes_ct_cbcdec_run(&c,iv,b,16);memcpy(a,b,8);memcpy(d+8*(i-1),b+8,8);
    }
    static const uint8_t check[8]={0xa6,0xa6,0xa6,0xa6,0xa6,0xa6,0xa6,0xa6};
    *len=n*8;cleanse(&c,sizeof c);cleanse(b,sizeof b);return eq(a,check,8);
}
static int suite(const uint8_t *p,unsigned t){return eq(p,oui,3)&&p[3]==t;}
static int rsn_ok(const uint8_t *p,size_t n){
    if(n<8||le16(p)!=1||!suite(p+2,4))return 0;
    unsigned count=le16(p+6);p+=8;n-=8;int found=0;
    if(!count||count>n/4)return 0;
    for(unsigned i=0;i<count;i++)found|=suite(p+4*i,4);
    if(!found)return 0;
    p+=4*count;n-=4*count;
    if(n<2)return 0;
    count=le16(p);p+=2;n-=2;found=0;
    if(!count||count>n/4)return 0;
    for(unsigned i=0;i<count;i++)found|=suite(p+4*i,2);
    p+=4*count;n-=4*count;
    if(!found||n==1)return 0;
    if(n>=2&&(le16(p)&BIT(6)))return 0; /* PMF required not supported */
    return 1;
}
static void reset_keys(struct wifi_station *s){
    cleanse(s->pmk,sizeof s->pmk);cleanse(s->ptk,sizeof s->ptk);
    cleanse(s->gtk,sizeof s->gtk);cleanse(s->snonce,sizeof s->snonce);
    cleanse(s->anonce,sizeof s->anonce);s->gtk_valid=0;
    memset(s->replay_group,0,8);s->tx_pn=0;memset(s->rx_pn,0,sizeof s->rx_pn);memset(s->group_pn,0,sizeof s->group_pn);
}
static void fail(struct wifi_station *s){
    if(s->state!=WIFI_DOWN&&s->state!=WIFI_FAILED&&s->ops.disconnected)s->ops.disconnected(s->arg);
    reset_keys(s);s->state=WIFI_FAILED;
}
void wifi_station_init(struct wifi_station *s,const struct wifi_radio_ops *ops,void *arg,const uint8_t mac[6]){
    memset(s,0,sizeof *s);s->ops=*ops;s->arg=arg;memcpy(s->mac,mac,6);
}
void wifi_station_stop(struct wifi_station *s){
    if(s->state!=WIFI_DOWN&&s->state!=WIFI_FAILED&&s->ops.disconnected)s->ops.disconnected(s->arg);
    reset_keys(s);s->state=WIFI_DOWN;
}
int wifi_station_join(struct wifi_station *s,const uint8_t *ssid,size_t n,unsigned ch,enum wifi_security sec,const uint8_t pmk[32],uint32_t now){
    if(!ssid||!n||n>32||!ch||ch>196||!s->ops.channel||!s->ops.tx||!s->ops.associated||
       (sec!=WIFI_OPEN&&sec!=WIFI_WPA2_PSK_CCMP)||(sec==WIFI_WPA2_PSK_CCMP&&(!pmk||!s->ops.random)))return 0;
    wifi_station_stop(s);
    if(!s->ops.channel(s->arg,ch)){fail(s);return 0;}
    memcpy(s->ssid,ssid,n);s->ssid_len=n;s->channel=ch;s->security=sec;
    if(sec==WIFI_WPA2_PSK_CCMP){
        memcpy(s->pmk,pmk,32);
        if(!s->ops.random(s->arg,s->snonce,32)){fail(s);return 0;}
        memcpy(s->rsn,rsn_psk,sizeof rsn_psk);s->rsn_len=sizeof rsn_psk;
    }else s->rsn_len=0;
    memset(s->ap,0,6);s->state=WIFI_LISTEN;s->deadline=now+TIMEOUT;return 1;
}
static void hdr(struct wifi_station *s,uint8_t *f,unsigned fc,const uint8_t *a1,const uint8_t *a3){
    memset(f,0,24);putle(f,fc);memcpy(f+4,a1,6);memcpy(f+10,s->mac,6);
    memcpy(f+16,a3,6);putle(f+22,(s->seq++&4095u)<<4);
}
static int auth(struct wifi_station *s,uint32_t now){
    uint8_t f[30];hdr(s,f,0xb0,s->ap,s->ap);memset(f+24,0,6);putle(f+26,1);
    if(!s->ops.tx(s->arg,f,sizeof f))return 0;
    s->state=WIFI_AUTH;s->deadline=now+TIMEOUT;return 1;
}
static int assoc(struct wifi_station *s,uint32_t now){
    uint8_t f[128];hdr(s,f,0,s->ap,s->ap);putle(f+24,(s->cap&0x0420)|1|(s->security?BIT(4):0));putle(f+26,1);
    unsigned n=28;f[n++]=0;f[n++]=s->ssid_len;memcpy(f+n,s->ssid,s->ssid_len);n+=s->ssid_len;
    unsigned r=s->rates_len>8?8:s->rates_len;
    f[n++]=1;f[n++]=r;memcpy(f+n,s->rates,r);n+=r;
    if(s->rates_len>r){f[n++]=50;f[n++]=s->rates_len-r;memcpy(f+n,s->rates+r,s->rates_len-r);n+=s->rates_len-r;}
    memcpy(f+n,s->rsn,s->rsn_len);n+=s->rsn_len;
    if(!s->ops.tx(s->arg,f,n))return 0;
    s->state=WIFI_ASSOC;s->deadline=now+TIMEOUT;return 1;
}
/* Listen passively to beacons; driver sets one permitted channel. */
static void beacon(struct wifi_station *s,const uint8_t *f,size_t n,uint32_t now){
    if(n<36||!eq(f+10,f+16,6)||(f[10]&1))return;
    if(s->state!=WIFI_LISTEN){if(eq(f+16,s->ap,6))s->last_beacon=now;return;}
    unsigned cap=le16(f+34);
    if(!(cap&1)||(cap&2)||((cap&16)!=0)!=(s->security!=WIFI_OPEN))return;
    int ssid=0,rsn=0;uint8_t channel=0;s->rates_len=0;s->ap_rsn_len=0;
    for(size_t i=36;i<n;){
        if(n-i<2||f[i+1]>n-i-2)return;
        unsigned id=f[i],l=f[i+1];const uint8_t *p=f+i+2;
        if(id==0)ssid=l==s->ssid_len&&eq(p,s->ssid,l);
        if(id==3&&l==1)channel=p[0];
        if(id==48&&rsn_ok(p,l)){rsn=1;s->ap_rsn_len=l+2;memcpy(s->ap_rsn,f+i,l+2);}
        if(id==1||id==50){
            for(unsigned j=0;j<l;j++){
                unsigned rate=p[j]&127;int supported=(rate==2||rate==4||rate==11||rate==22||rate==12||rate==18||rate==24||rate==36||rate==48||rate==72||rate==96||rate==108);
                if(!supported){if(p[j]&128)return;continue;}
                if(s->rates_len<sizeof s->rates)s->rates[s->rates_len++]=p[j];
            }
        }
        i+=l+2;
    }
    if(!ssid||!s->rates_len||(channel&&channel!=s->channel)||(s->security&&!rsn))return;
    memcpy(s->ap,f+16,6);s->cap=cap;s->last_beacon=now;
    if(!auth(s,now))fail(s);
}
/* IEEE 802.11 CCMP AES-CCM: nonce priority/A2/PN, masked MAC header AAD. */
static int ccmp(const uint8_t key[16],const uint8_t *h,unsigned hlen,uint64_t pn,uint8_t *data,size_t len,uint8_t tag[8],int enc){
    uint8_t nonce[13],aad[24];unsigned qos=hlen==26,tid=qos?(h[24]&15):0;
    nonce[0]=tid;memcpy(nonce+1,h+10,6);
    for(unsigned i=0;i<6;i++)nonce[7+i]=(uint8_t)(pn>>(8*(5-i)));
    aad[0]=h[0]&0x8f;aad[1]=h[1]&0xc7;memcpy(aad+2,h+4,18);
    aad[20]=h[22]&15;aad[21]=0;if(qos){aad[22]=tid;aad[23]=0;}
    br_aes_ct_ctrcbc_keys a;br_ccm_context c;
    br_aes_ct_ctrcbc_init(&a,key,16);br_ccm_init(&c,&a.vtable);
    if(!br_ccm_reset(&c,nonce,sizeof nonce,qos?24:22,len,8)){cleanse(&a,sizeof a);return 0;}
    br_ccm_aad_inject(&c,aad,qos?24:22);br_ccm_flip(&c);br_ccm_run(&c,enc,data,len);
    int ok;if(enc){br_ccm_get_tag(&c,tag);ok=1;}else ok=br_ccm_check_tag(&c,tag)!=0;
    cleanse(&a,sizeof a);cleanse(&c,sizeof c);return ok;
}
static int send_data(struct wifi_station *s,const uint8_t dst[6],const uint8_t *payload,size_t n,int protect){
    if(n>1508)return 0;
    uint8_t f[24+8+1508+8];hdr(s,f,0x0108|(protect?0x4000:0),s->ap,dst);
    if(!protect){memcpy(f+24,payload,n);return s->ops.tx(s->arg,f,24+n);}
    if(s->tx_pn>=0xffffffffffffULL){fail(s);return 0;}
    uint64_t pn=++s->tx_pn;uint8_t *c=f+24;
    c[0]=pn;c[1]=pn>>8;c[2]=0;c[3]=0x20;c[4]=pn>>16;c[5]=pn>>24;c[6]=pn>>32;c[7]=pn>>40;
    memcpy(c+8,payload,n);
    if(!ccmp(s->ptk+32,f,24,pn,c+8,n,c+8+n,1))return 0;
    return s->ops.tx(s->arg,f,24+8+n+8);
}
int wifi_station_send(struct wifi_station *s,const uint8_t *f,size_t n){
    if(!f||s->state!=WIFI_UP||n<14||n>1514||!eq(f+6,s->mac,6)||be16(f+12)<1536||be16(f+12)==0x888e)return 0;
    uint8_t p[1508];memcpy(p,snap,6);memcpy(p+6,f+12,n-12);
    return send_data(s,f,p,n-6,s->security!=WIFI_OPEN);
}
/* EAPOL-Key offsets include the 4-byte EAPOL header. */
static int key_reply(struct wifi_station *s,const uint8_t *request,unsigned info,const uint8_t *nonce,const uint8_t *kd,unsigned kn,int protect){
    uint8_t p[8+99+64],mac[20];memcpy(p,snap,6);p[6]=0x88;p[7]=0x8e;
    uint8_t *e=p+8;memset(e,0,99+kn);e[0]=request[0];e[1]=3;putbe(e+2,95+kn);e[4]=2;
    putbe(e+5,info);memcpy(e+9,request+9,8);if(nonce)memcpy(e+17,nonce,32);
    putbe(e+97,kn);if(kn)memcpy(e+99,kd,kn);
    hmac(s->ptk,16,e,99+kn,mac);memcpy(e+81,mac,16);
    return send_data(s,s->ap,p,8+99+kn,protect);
}
static int verify_mic(struct wifi_station *s,const uint8_t *e,size_t n){
    uint8_t b[1024],mic[20];if(n>sizeof b)return 0;
    memcpy(b,e,n);memset(b+81,0,16);hmac(s->ptk,16,b,n,mic);return eq(mic,e+81,16);
}
static int gtk_parse(struct wifi_station *s,const uint8_t *e,size_t n,int group){
    uint8_t d[928];if(n<99||n-99>sizeof d)return 0;
    size_t l=n-99;memcpy(d,e+99,l);
    if(!unwrap(s->ptk+16,d,&l)){cleanse(d,sizeof d);return 0;}
    int found=0,rsn=0;uint8_t key[16],id=0;
    for(size_t i=0;i<l;){
        if(d[i]==0xdd&&(i+1==l||d[i+1]==0))break; /* key-data padding */
        if(l-i<2||d[i+1]>l-i-2){found=0;break;}
        unsigned t=d[i],k=d[i+1];const uint8_t *v=d+i+2;
        if(t==48&&k+2==s->ap_rsn_len&&eq(d+i,s->ap_rsn,k+2))rsn=1;
        if(t==221&&k==22&&eq(v,oui,3)&&v[3]==1&&(v[4]&3)!=0){id=v[4]&3;memcpy(key,v+6,16);found=1;}
        i+=2+k;
    }
    int ok=found&&(group||rsn);
    if(ok){
        /* Reject same GTK under a new handshake: do not reset replay state for an old key. */
        if(!s->gtk_valid||!eq(s->gtk,key,16)){
            memcpy(s->gtk,key,16);s->gtk_id=id;s->gtk_valid=1;
            uint64_t rsc=0;for(unsigned i=0;i<6;i++)rsc|=(uint64_t)e[65+i]<<(i*8);
            for(unsigned i=0;i<17;i++)s->group_pn[i]=rsc;
        }else if(s->gtk_id!=id)ok=0;
    }
    cleanse(key,sizeof key);cleanse(d,sizeof d);return ok;
}
static void eapol(struct wifi_station *s,const uint8_t *e,size_t n,uint32_t now,int protected_frame){
    if(!s->security||n<99||n>1024||e[0]<1||e[0]>3||e[1]!=3||e[4]!=2||be16(e+2)+4u!=n||be16(e+97)+99u!=n)return;
    unsigned info=be16(e+5);
    if((info&7)!=2||(info&(BIT(10)|BIT(11)|BIT(12+1)|BIT(14)|BIT(15)))||!(info&BIT(7)))return;
    /* M1: descriptor v2, pairwise, ACK, no MIC/Install/Secure. */
    if(info==0x008a&&(s->state==WIFI_KEY1||s->state==WIFI_KEY3)&&!protected_frame&&be16(e+7)==16){
        if(s->state==WIFI_KEY3){
            int cmpv=cmp(e+9,s->replay1,8);
            if(cmpv<0||(cmpv==0&&!eq(e+17,s->anonce,32)))return;
            if(cmpv>0&&!s->ops.random(s->arg,s->snonce,32)){fail(s);return;}
        }
        memcpy(s->replay1,e+9,8);memcpy(s->anonce,e+17,32);derive_ptk(s);
        if(!key_reply(s,e,0x010a,s->snonce,s->rsn,s->rsn_len,0)){fail(s);return;}
        s->state=WIFI_KEY3;s->deadline=now+TIMEOUT;return;
    }
    /* M3: Install, ACK, MIC, Secure, encrypted key data, pairwise. */
    if(info==0x13ca&&(s->state==WIFI_KEY3||s->state==WIFI_UP)&&eq(e+17,s->anonce,32)&&verify_mic(s,e,n)&&be16(e+7)==16){
        if(s->state==WIFI_UP){
            if(eq(e+9,s->replay3,8))key_reply(s,e,0x030a,0,0,0,0); /* no reinstall */
            return;
        }
        if(cmp(e+9,s->replay1,8)<=0||!gtk_parse(s,e,n,0))return;
        memcpy(s->replay3,e+9,8);memcpy(s->replay_group,e+9,8);
        if(!key_reply(s,e,0x030a,0,0,0,0)){fail(s);return;}
        s->state=WIFI_UP;cleanse(s->pmk,sizeof s->pmk);return;
    }
    /* Group rekey, only on an already encrypted link; same replay is a retransmission. */
    if(info==0x1382&&s->state==WIFI_UP&&protected_frame&&verify_mic(s,e,n)){
        int r=cmp(e+9,s->replay_group,8);
        if(r<0||(r==0&&eq(s->replay_group,s->replay3,8)))return;
        if(r>0){if(!gtk_parse(s,e,n,1))return;memcpy(s->replay_group,e+9,8);}
        if(!key_reply(s,e,0x0302,0,0,0,1))fail(s);
    }
}
static void rx_data(struct wifi_station *s,const uint8_t *f,size_t n,uint32_t now){
    unsigned fc=le16(f);unsigned subtype=(fc>>4)&15;
    if((fc&0x0300)!=0x0200||!eq(f+10,s->ap,6)||(!eq(f+4,s->mac,6)&&!(f[4]&1))||
       (fc&0x8400)||(le16(f+22)&15)||(subtype!=0&&subtype!=8))return;
    if(s->state!=WIFI_KEY1&&s->state!=WIFI_KEY3&&s->state!=WIFI_UP)return;
    unsigned hl=subtype==8?26:24;if(n<hl+8||(hl==26&&(f[24]&128)))return;
    unsigned tid=hl==26?(f[24]&15):0;int protected_frame=(fc&0x4000)!=0;
    const uint8_t *p=f+hl;size_t l=n-hl;uint8_t b[1508];
    if(protected_frame){
        if(s->state!=WIFI_UP||!s->security||l<24||l-16>sizeof b||
           p[2]!=0||(p[3]&0x3f)!=0x20)return;
        int group=f[4]&1;unsigned id=p[3]>>6;
        if((!group&&id)||(group&&(!s->gtk_valid||id!=s->gtk_id)))return;
        uint64_t pn=(uint64_t)p[0]|((uint64_t)p[1]<<8);
        for(unsigned i=0;i<4;i++)pn|=(uint64_t)p[4+i]<<(16+8*i);
        uint64_t *last=group?&s->group_pn[tid]:&s->rx_pn[tid];
        if(pn<=*last)return;
        l-=16;memcpy(b,p+8,l);uint8_t tag[8];memcpy(tag,p+8+l,8);
        if(!ccmp(group?s->gtk:s->ptk+32,f,hl,pn,b,l,tag,0))return;
        *last=pn;p=b;
    }
    if(l<8||l>1508||!eq(p,snap,6))return;
    if(be16(p+6)==0x888e){
        if(eq(f+4,s->mac,6)&&eq(f+16,s->ap,6))eapol(s,p+8,l-8,now,protected_frame);
        return;
    }
    if(s->state!=WIFI_UP||protected_frame!=(s->security!=WIFI_OPEN)||!s->ops.ethernet||be16(p+6)<1536)return;
    uint8_t eth[1514];memcpy(eth,f+4,6);memcpy(eth+6,f+16,6);memcpy(eth+12,p+6,l-6);
    s->ops.ethernet(s->arg,eth,l+6);
}
void wifi_station_rx(struct wifi_station *s,const uint8_t *f,size_t n,uint32_t now){
    if(!f||n<24||n>4096||s->state==WIFI_DOWN||s->state==WIFI_FAILED||(f[0]&3))return;
    unsigned fc=le16(f);unsigned type=fc&0xfc;
    if(type==0x80){beacon(s,f,n,now);return;}
    if((fc&12)==8){rx_data(s,f,n,now);return;}
    if((fc&0x4700)||!eq(f+4,s->mac,6)||!eq(f+10,s->ap,6)||!eq(f+16,s->ap,6))return;
    if((type==0xc0||type==0xa0)&&n>=26){fail(s);return;}
    if(type==0xb0&&s->state==WIFI_AUTH&&n>=30&&le16(f+24)==0&&le16(f+26)==2){
        if(le16(f+28)||!assoc(s,now))fail(s);
    }else if(type==0x10&&s->state==WIFI_ASSOC&&n>=30){
        s->aid=le16(f+28)&0x3fff;
        if(le16(f+26)||!s->aid||s->aid>2007||!s->ops.associated(s->arg,s->ap,s->aid)){fail(s);return;}
        s->state=s->security?WIFI_KEY1:WIFI_UP;s->deadline=now+TIMEOUT;
    }
}
void wifi_station_tick(struct wifi_station *s,uint32_t now){
    if(s->state==WIFI_UP){if((int32_t)(now-s->last_beacon)>10000)fail(s);}
    else if(s->state!=WIFI_DOWN&&s->state!=WIFI_FAILED&&(int32_t)(now-s->deadline)>=0)fail(s);
}
