#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include "../kernel_parts/07e_network_readiness.h"
#include "../services/task_scheduler.h"
static TaskResult step(void*,unsigned){return {TASK_READY,0};}
static unsigned fixture(unsigned char p[300],unsigned char type){
    memset(p,0,300);p[0]=2;p[1]=1;p[2]=6;
    p[4]=0x12;p[5]=0x34;p[6]=0x56;p[7]=0x78;
    p[16]=10;p[17]=0;p[18]=2;p[19]=15;
    for(unsigned i=0;i<6;i++)p[28+i]=(unsigned char)(i+2);
    p[236]=0x63;p[237]=0x82;p[238]=0x53;p[239]=0x63;
    const unsigned char opts[]={53,1,type,54,4,10,0,2,2,1,4,255,255,255,0,
                                 3,4,10,0,2,2,6,4,10,0,2,3,255};
    memcpy(p+240,opts,sizeof opts);return 240+sizeof opts;
}
int main(){
    unsigned char p[300],mac[]={2,3,4,5,6,7};NetDhcpReply r;
    unsigned n=fixture(p,2);
    assert(net_decode_dhcp(p,n,67,0x12345678,2,mac,&r));
    assert(r.ip==0x0a00020f&&r.server==0x0a000202&&r.gateway==0x0a000202&&r.dns==0x0a000203);
    assert(!net_decode_dhcp(p,n,68,0x12345678,2,mac,&r));
    assert(!net_decode_dhcp(p,n,67,0x12345679,2,mac,&r));
    assert(!net_decode_dhcp(p,n,67,0x12345678,5,mac,&r));
    assert(!net_decode_dhcp(p,n-1,67,0x12345678,2,mac,&r));
    p[244]=250;assert(!net_decode_dhcp(p,n,67,0x12345678,2,mac,&r));
    n=fixture(p,5);assert(net_decode_dhcp(p,n,67,0x12345678,5,mac,&r));
    p[28]^=1;assert(!net_decode_dhcp(p,n,67,0x12345678,5,mac,&r));
    assert(net_ready_stage(false,false,false,false)==NET_READY_NO_INTERFACE);
    assert(net_ready_stage(true,false,true,true)==NET_READY_NO_LINK);
    assert(net_ready_stage(true,true,false,false)==NET_READY_NO_IP);
    assert(net_ready_stage(true,true,true,false)==NET_READY_NO_DNS);
    assert(net_ready_stage(true,true,true,true)==NET_READY_CONFIGURED);
    assert(net_target_route(0x0a00020f,0xffffff00,0,0x0a000202));
    assert(!net_target_route(0x0a00020f,0xffffff00,0,0x08080808));
    assert(net_target_route(0x0a00020f,0xffffff00,0x0a000202,0x08080808));
    assert(!net_target_route(0,0xffffff00,0x0a000202,0x08080808));
    TaskScheduler t;
    // Settings use a dedicated slot outside the four guest network slots.
    assert(t.create(TASK_IO,0,"Browser",true,false,nullptr,step));
    assert(t.create(TASK_IO,4,"Settings",true,false,nullptr,step));
    assert(!t.create(TASK_IO,4,"Duplicate",true,false,nullptr,step));
    puts("PASS: readiness stages, route checks, DHCP OFFER/ACK validation, separate settings/browser task slots");
}
