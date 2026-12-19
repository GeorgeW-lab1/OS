#include <stdio.h>
#include <string.h>
#include <assert.h>
#define _start web_guest_entry
#include "../web.c"
#undef _start
int main(void) {
    char host[64], path[192], out[URL_LEN]; unsigned port;
    assert(!parse_url("https://example.org",host,&port,path));
    assert(port==443 && !strcmp(host,"example.org") && !strcmp(path,"/"));
    assert(!parse_url("https://example.org:8443/a?b=c#fragment",host,&port,path));
    assert(port==8443 && !strcmp(path,"/a?b=c"));
    assert(!parse_url("http://example.org",host,&port,path) && port==80);
    assert(parse_url("https://example.org:0/",host,&port,path)<0);
    assert(parse_url("https://example.org:1:2/",host,&port,path)<0);
    assert(parse_url("https://example.org:65536/",host,&port,path)<0);
    resolve_url("https://example.org/a/b","next",out);
    assert(!strcmp(out,"https://example.org/a/next"));
    resolve_url("https://example.org/a/b","//other.example/a",out);
    assert(!strcmp(out,"https://other.example/a"));
    resolve_url("https://example.org/a/b","../z",out);
    assert(!strcmp(out,"https://example.org/z"));
    puts("PASS: HTTP/HTTPS default ports, custom port, invalid ports, queries, HTTPS relative and scheme-relative links");
}
