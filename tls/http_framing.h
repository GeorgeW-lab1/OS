/* Incremental HTTP/1.x response framing for TLS GET.
 * Only unambiguous Content-Length and final chunked framing permit ending
 * before TLS close_notify. Close-delimited responses still require it.
 * Return values: -1 malformed, 0 incomplete, 1 complete, 2 close-delimited.
 */
typedef struct {
    size_t scan, pos, remaining;
    int mode; /* 0 headers, 1 length, 2 chunk size, 3 chunk data, 4 trailers, 5 close */
} http_frame;
static int hf_lower(int c){return c>='A'&&c<='Z'?c+32:c;}
static int hf_match(const unsigned char *p,size_t n,const char *s){
    size_t i=0;while(i<n&&s[i]&&hf_lower(p[i])==hf_lower(s[i]))++i;
    return i==n&&!s[i];
}
static int hf_line(const unsigned char *b,size_t p,size_t n,size_t *end){
    size_t i;
    for(i=p;i<n;i++){
        if(b[i]=='\n'){
            if(i==p||b[i-1]!='\r')return -1;
            *end=i-1;return 1;
        }
        if(!b[i]||(b[i]=='\r'&&i+1<n&&b[i+1]!='\n'))return -1;
    }
    return 0;
}
static int hf_parse(http_frame *f,const unsigned char *b,size_t n){
    size_t i,e,p,v,z,cl=0;
    int has_cl=0,has_te=0,r;
    if(!f->mode){
        /* Search only newly available bytes, including the boundary overlap. */
        while(f->scan+3<n &&
              !(b[f->scan]=='\r'&&b[f->scan+1]=='\n'&&b[f->scan+2]=='\r'&&b[f->scan+3]=='\n')){
            ++f->scan;if(f->scan>32768)return -1;
        }
        if(f->scan+3>=n)return 0;
        z=f->scan+4;
        if(hf_line(b,0,z,&e)!=1||e<12||!hf_match(b,7,"HTTP/1.")||
           (b[7]!='0'&&b[7]!='1')||b[8]!=' '||
           b[9]<'2'||b[9]>'5'||b[10]<'0'||b[10]>'9'||b[11]<'0'||b[11]>'9'||
           (e>12&&b[12]!=' '))return -1;
        p=e+2;
        while(p<z-2){
            if(hf_line(b,p,z,&e)!=1)return -1;
            i=p;while(i<e&&b[i]!=':')++i;
            if(i==p||i==e)return -1;
            for(v=p;v<i;v++)if(b[v]<=32||b[v]>=127)return -1;
            v=i+1;while(v<e&&(b[v]==' '||b[v]=='\t'))++v;
            {size_t end=e;
             while(end>v&&(b[end-1]==' '||b[end-1]=='\t'))--end;
             if(hf_match(b+p,i-p,"Content-Length")){
                size_t k;
                if(has_cl++||v==end)return -1;
                for(k=v;k<end;k++){
                    unsigned d=(unsigned)(b[k]-'0');
                    if(d>9||cl>(2147483647u-d)/10)return -1;
                    cl=cl*10+d;
                }
             }else if(hf_match(b+p,i-p,"Transfer-Encoding")){
                if(has_te++||!hf_match(b+v,end-v,"chunked"))return -1;
             }}
            p=e+2;
        }
        if(has_cl&&has_te)return -1; /* reject ambiguous framing */
        f->pos=z;
        if((b[9]=='2'&&b[10]=='0'&&b[11]=='4')||(b[9]=='3'&&b[10]=='0'&&b[11]=='4')){
            f->mode=1;f->remaining=0;
        }else if(has_cl){f->mode=1;f->remaining=cl;}
        else if(has_te)f->mode=2;
        else f->mode=5;
    }
    if(f->mode==1)return n-f->pos==f->remaining?1:n-f->pos<f->remaining?0:-1;
    if(f->mode==5)return 2;
    for(;;){
        if(f->mode==2){
            size_t count=0;int digits=0;
            r=hf_line(b,f->pos,n,&e);
            if(r!=1)return r<0||n-f->pos>1024?-1:0;
            if(e-f->pos>1024)return -1;
            for(i=f->pos;i<e&&b[i]!=';';i++){
                int c=hf_lower(b[i]),d;
                if(c>='0'&&c<='9')d=c-'0';else if(c>='a'&&c<='f')d=c-'a'+10;else return -1;
                if(count>(2147483647u-(unsigned)d)/16)return -1;
                count=count*16+(unsigned)d;++digits;
            }
            if(!digits)return -1;
            f->pos=e+2;f->remaining=count;f->mode=count?3:4;
        }else if(f->mode==3){
            if(n-f->pos<f->remaining+2)return 0;
            f->pos+=f->remaining;
            if(b[f->pos]!='\r'||b[f->pos+1]!='\n')return -1;
            f->pos+=2;f->mode=2;
        }else if(f->mode==4){
            r=hf_line(b,f->pos,n,&e);
            if(r!=1)return r<0||n-f->pos>8192?-1:0;
            if(e-f->pos>8192)return -1;
            if(e==f->pos)return e+2==n?1:-1;
            /* Trailer lines must be fields, not a second status line. */
            for(i=f->pos;i<e&&b[i]!=':';i++)if(b[i]<=32||b[i]>=127)return -1;
            if(i==f->pos||i==e)return -1;
            f->pos=e+2;
        }
    }
}
