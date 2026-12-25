#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../tls/http_framing.h"
static int framed(const char *s){
    http_frame f={0};size_t n=strlen(s),i;int r=0;
    for(i=1;i<=n;i++){
        r=hf_parse(&f,(const unsigned char*)s,i);
        if(r<0)return r;
        if(r==1&&i<n)return -1;
    }
    return r;
}
int main(void){
    assert(framed("HTTP/1.1 200 OK\r\nContent-Length: 3\r\n\r\nabc")==1);
    assert(framed("HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nabc")==0);
    assert(framed("HTTP/1.1 200 OK\r\nContent-Length: 4\r\nContent-Length: 3\r\n\r\nabc")==-1);
    assert(framed("HTTP/1.1 200 OK\r\nContent-Length: 3\r\nTransfer-Encoding: chunked\r\n\r\nabc")==-1);
    assert(framed("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3;foo=bar\r\nabc\r\n0\r\nValid: x\r\n\r\n")==1);
    assert(framed("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n0\r\n")==0);
    assert(framed("HTTP/1.0 200 OK\r\n\r\nabc")==2);
    puts("PASS: incremental HTTP response framing, malformed/ambiguous boundaries, chunk extensions/trailers");
    return 0;
}
