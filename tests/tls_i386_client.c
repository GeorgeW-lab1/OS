/* Linux test harness for the *same* freestanding i386 TLS library.
 * The socket is inherited as stdin/stdout. Only the harness uses syscalls. */
#include "../tls/tls_client.h"
#include "../tls/hw_random.h"
#ifndef TLS_TEST_NATIVE
void *memcpy(void *d,const void *s,size_t n) {
    unsigned char *a=d; const unsigned char *b=s; while(n--) *a++=*b++; return d;
}
void *memmove(void *d,const void *s,size_t n) {
    unsigned char *a=d; const unsigned char *b=s;
    if(a<=b) return memcpy(d,s,n); while(n) { --n; a[n]=b[n]; } return d;
}
void *memset(void *d,int c,size_t n) {
    unsigned char *a=d; while(n--) *a++=(unsigned char)c; return d;
}
int memcmp(const void *x,const void *y,size_t n) {
    const unsigned char *a=x,*b=y; while(n--) { if(*a!=*b) return *a-*b; ++a;++b; } return 0;
}
size_t strlen(const char *s) { size_t n=0; while(s[n])++n; return n; }
static int sys3(int nr,unsigned a,unsigned b,unsigned c) {
    int ret; asm volatile("int $0x80":"=a"(ret):"a"(nr),"b"(a),"c"(b),"d"(c):"memory"); return ret;
}
static int rd(void *ctx,unsigned char *data,size_t n) {
    (void)ctx; int r=sys3(3,0,(unsigned)data,n>97?97:n); return r>0?r:-1;
}
static int wr(void *ctx,const unsigned char *data,size_t n) {
    (void)ctx; int r=sys3(4,1,(unsigned)data,n>113?113:n); return r>0?r:-1;
}
static int now_utc(void) { return sys3(13,0,0,0); }
#else
/* Host-native fixture for systems unable to execute static i386 binaries. */
#include <unistd.h>
#include <time.h>
#include <string.h>
static int rd(void *ctx,unsigned char *data,size_t n) {
    (void)ctx; int r=(int)read(0,data,n>97?97:n); return r>0?r:-1;
}
static int wr(void *ctx,const unsigned char *data,size_t n) {
    (void)ctx; int r=(int)write(1,data,n>113?113:n); return r>0?r:-1;
}
static int now_utc(void) { return (int)time(0); }
#define test_main main
#endif
static unsigned char response[48000];
static uint32_t seed[TLS_HW_SEED_WORDS];
int test_main(int argc,char **argv) {
    if(argc!=3) return 100;
    int t=now_utc();
    if(t<0) return 101;
    /* Exercise the same CPU RNG used by the RTOS kernel, not getrandom(). */
    if(argv[2][0]!='r' && tls_hw_random_seed(seed)==TLS_HW_RNG_NONE) return 101;
    uint32_t days=719528u+(unsigned)t/86400u, secs=(unsigned)t%86400u;
    if(argv[2][0]=='e') days+=60;
    if(argv[2][0]=='n') days-=60;
    if(argv[2][0]=='c') days=0;
    // Known epoch and leap-date conversion; catches off-by-one on bare CMOS dates.
    if(tls_date_days(2000,1,1)!=730485u || tls_date_days(2000,2,29)!=730544u ||
       tls_date_days(2001,2,29)!=0) return 102;
    const char req[]="GET / HTTP/1.0\r\nHost: test.local\r\nConnection: close\r\n\r\n";
    unsigned got=0,flags=0;
    int rc=tls_get(argv[1],req,sizeof req-1,response,sizeof response,&got,&flags,days,secs,
        seed,argv[2][0]=='r'?0:sizeof seed,rd,wr,0);
    for(unsigned i=0;i<TLS_HW_SEED_WORDS;++i) ((volatile uint32_t *)seed)[i]=0;
    if(rc) return got ? 103 : -rc;
    const char body[]="HTTP/1.0 200 OK\r\n";
    if(got<sizeof body-1 || memcmp(body,response,sizeof body-1)) return 104;
    if(argv[2][0]=='t') return (got==sizeof response && flags==1)?0:105;
    return (!flags && got<sizeof response)?0:106;
}
