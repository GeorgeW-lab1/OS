/* Host tests exercise the exact renderer / script / form code in web.c
 * without touching the guest I/O ports. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define _start web_guest_entry
#include "../web.c"
#undef _start
static void html(const char *s){
    lay_reset();js_reset();parse_html(s,(int)strlen(s));flush_text();lay_flush();
}
static int pool_contains(const char *s){
    size_t n=strlen(s);int i;
    /* Text pool stores independent words with no intervening whitespace. */
    for(i=0;i+(int)n<=s_pool_n;i++)if(!memcmp(s_pool+i,s,n))return 1;
    return 0;
}
int main(void){
    char out[URL_LEN],host[64],path[192];unsigned port;
    strcpy(s_cur,"https://www.google.com/");
    html("<title>Initial</title><p>Before</p><script>const n = 5;"
         "let x = (n+2)*3; document.writeln('Result: '+x); document.title='Updated';</script>"
         "<script>x=x+1;document.write(x);</script><p>After</p>");
    assert(js_ok==2&&js_bad==0);
    assert(!strcmp(s_title,"Updated")&&pool_contains("Result:21")&&pool_contains("22")&&pool_contains("After"));
    html("<script>const x=1;</script><script>x=3;</script>"
         "<script>document.write(x);</script><script>while(true){}</script>");
    assert(js_ok==2&&js_bad==2&&js_vars[js_find("x")].value.num==1);
    html("<script type='application/json'>document.write('BAD');</script>"
         "<script src='other.js'>document.write('BAD');</script>"
         "<script>document.write('unfinished')");
    assert(js_ok==0&&js_bad==0&&!pool_contains("BAD"));
    html("<script>let x = 1000000000 * 2;</script><script>let y=1/0;</script>"
         "<script>let z=((((((((((((((1))))))))))))));</script>");
    assert(js_ok==0&&js_bad==3&&js_nv==0);
    html("<form action='/search' method='GET'><input type='hidden' name='bad'>"
         "<input type='search' name='q'></form>"
         "<form method='post'><input name='password' type='text'></form>"
         "<a href='/search?q=a&amp;lang=en'>Link</a>");
    assert(s_link_n==2&&!strcmp(s_field[0],"q")&&!strcmp(s_links[0],"/search"));
    assert(!strcmp(s_links[1],"/search?q=a&lang=en"));
    assert(form_url(s_cur,s_links[0],s_field[0],"a & b+c",out));
    assert(!strcmp(out,"https://www.google.com/search?q=a+%26+b%2Bc"));
    assert(!parse_url(out,host,&port,path)&&port==443);
    assert(!form_url(s_cur,"http://example.org/","q","abc",out));
    assert(!form_url(s_cur,"javascript:alert(1)","q","abc",out));
    strcpy(s_cur,"home.htm");
    html("<form action='https://www.google.com/search'><textarea name='q'></textarea></form>");
    assert(s_link_n==1&&form_url(s_cur,s_links[0],s_field[0],"hello world",out));
    assert(!strcmp(out,"https://www.google.com/search?q=hello+world"));
    html("<p>New document</p><script>document.write(x);</script>");
    assert(js_ok==0&&js_bad==1&&js_nv==0);
    puts("PASS: inline scripts, arithmetic, variables, const, title, isolation, unsupported syntax, GET forms, URL encoding, HTTPS-only form from secure page");
    return 0;
}
