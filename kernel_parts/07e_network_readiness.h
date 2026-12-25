#pragma once
// Pure readiness policy; reused by browser requests, settings and tests.
// A configured link is not proof of Internet access.
enum NetReadyStage { NET_READY_NO_INTERFACE, NET_READY_NO_LINK, NET_READY_NO_IP,
                     NET_READY_NO_DNS, NET_READY_CONFIGURED };
static inline NetReadyStage net_ready_stage(bool iface, bool link, bool ip, bool dns) {
    if (!iface) return NET_READY_NO_INTERFACE;
    if (!link) return NET_READY_NO_LINK;
    if (!ip) return NET_READY_NO_IP;
    if (!dns) return NET_READY_NO_DNS;
    return NET_READY_CONFIGURED;
}
static inline bool net_target_route(unsigned ip,unsigned mask,unsigned gw,unsigned target) {
    return ip && target && (((ip & mask) == (target & mask)) || gw);
}

// DHCP reply decoder with bounded option parsing. The caller matches the
// offer and corresponding ACK from the server selected by the request.
struct NetDhcpReply { unsigned ip, server, mask, gateway, dns; };
static inline unsigned net_ipv4_read(const unsigned char* p) {
    return ((unsigned)p[0]<<24)|((unsigned)p[1]<<16)|((unsigned)p[2]<<8)|p[3];
}
static inline bool net_decode_dhcp(const unsigned char* b,unsigned n,unsigned source_port,
                                   unsigned xid,unsigned char want,const unsigned char mac[6],
                                   NetDhcpReply* out) {
    if(!b||!mac||!out||n<240||source_port!=67||b[0]!=2||b[1]!=1||b[2]!=6||
       net_ipv4_read(b+4)!=xid)return false;
    for(unsigned i=0;i<6;i++)if(b[28+i]!=mac[i])return false;
    if(b[236]!=0x63||b[237]!=0x82||b[238]!=0x53||b[239]!=0x63)return false;
    NetDhcpReply v={};v.ip=net_ipv4_read(b+16);
    unsigned type=0;bool end=false;
    for(unsigned i=240;i<n;){
        unsigned o=b[i++];
        if(o==255){end=true;break;}
        if(o==0)continue;
        if(i>=n)return false;
        unsigned len=b[i++];
        if(len>n-i)return false;
        if(o==53){if(len!=1||type)return false;type=b[i];}
        else if(o==54){if(len!=4||v.server)return false;v.server=net_ipv4_read(b+i);}
        else if(o==1&&len==4)v.mask=net_ipv4_read(b+i);
        else if(o==3&&len>=4)v.gateway=net_ipv4_read(b+i);
        else if(o==6&&len>=4)v.dns=net_ipv4_read(b+i);
        i+=len;
    }
    if(!end||type!=want||!v.ip||!v.server)return false;
    *out=v;return true;
}
