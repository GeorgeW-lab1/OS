/* Tiny, bounded JavaScript subset for web.c. No native-code evaluation,
 * filesystem, networking, events, loops, or arbitrary host access.
 * Supported: declarations/assignment, integer/string expressions, + - * / %,
 * parentheses, document.write/writeln (text output), document.title assignment.
 * All state is document-local. Unsupported syntax stops the current script.
 * Integers are deliberately restricted to +/- 1000000000.
 */
/* TCC lowers structure assignment and return values to memmove. The guest
 * is freestanding, so provide the required runtime routine only there. */
#ifdef __TINYC__
void *memmove(void *dst,const void *src,unsigned long n) {
    unsigned char *d=dst; const unsigned char *s=src;
    if((unsigned long)d <= (unsigned long)s) {
        unsigned long i; for(i=0;i<n;i++)d[i]=s[i];
    } else while(n){--n;d[n]=s[n];}
    return dst;
}
#endif
#define JS_STR 256
#define JS_VARS 32
#define JS_DEPTH 12
#define JS_LIMIT 8192
typedef struct { int str, num; char text[JS_STR]; } js_value;
typedef struct { char name[32]; int immutable; js_value value; } js_var;
static js_var js_vars[JS_VARS];
static int js_nv, js_ok, js_bad;
typedef struct { const char *p, *end; int err, depth; } js_parser;
static void js_reset(void) { js_nv=js_ok=js_bad=0; }
static int js_digit(int c) { return c>='0' && c<='9'; }
static int js_id(int c) { return w_is_alpha(c)||c=='_'||c=='$'; }
static int js_peek(js_parser *j) { return j->p<j->end? (unsigned char)*j->p : 0; }
static void js_ws(js_parser *j) {
    for (;;) {
        while(j->p<j->end && w_is_ws(*j->p)) ++j->p;
        if(j->end-j->p<2 || j->p[0]!='/') return;
        if(j->p[1]=='/') { j->p+=2; while(j->p<j->end && *j->p!='\n') ++j->p; }
        else if(j->p[1]=='*') {
            j->p+=2;
            while(j->end-j->p>=2 && !(j->p[0]=='*'&&j->p[1]=='/')) ++j->p;
            if(j->end-j->p<2){j->err=1;return;} j->p+=2;
        } else return;
    }
}
static int js_take(js_parser *j,int c) {
    js_ws(j); if(js_peek(j)==c && j->p<j->end){++j->p;return 1;} return 0;
}
static void js_need(js_parser *j,int c) { if(!js_take(j,c)) j->err=1; }
static void js_name(js_parser *j,char *out) {
    int n=0; js_ws(j);
    if(!js_id(js_peek(j))) {j->err=1;out[0]=0;return;}
    while(js_id(js_peek(j))||js_digit(js_peek(j))) {
        if(n>=31) j->err=1; else out[n++]=*j->p;
        ++j->p;
    }
    out[n]=0;
}
static int js_find(const char *name) {
    int k; for(k=0;k<js_nv;k++) if(w_eq(name,js_vars[k].name)) return k; return -1;
}
static js_value js_number(int n) { js_value v; v.str=0;v.num=n;v.text[0]=0;return v; }
static const char *js_text(js_value *v) { if(!v->str) w_itoa(v->num,v->text); return v->text; }
static js_value js_expr(js_parser *j);
static js_value js_atom(js_parser *j) {
    js_value v=js_number(0); int c,n=0;
    js_ws(j); c=js_peek(j);
    if(j->err||j->depth>=JS_DEPTH){j->err=1;return v;}
    if(c=='(' || c=='-' || c=='+') {
        ++j->p; ++j->depth;
        if(c=='(') {v=js_expr(j);js_need(j,')');}
        else {v=js_atom(j);if(v.str)j->err=1;else if(c=='-')v.num=-v.num;}
        --j->depth;return v;
    }
    if(c=='"' || c=='\'') {
        int q=c; ++j->p; v.str=1;
        while(j->p<j->end && js_peek(j)!=q) {
            c=(unsigned char)*j->p++;
            if(c=='\\') {
                if(j->p==j->end){j->err=1;break;}
                c=(unsigned char)*j->p++;
                if(c=='n') c='\n'; else if(c=='t') c='\t'; else if(c=='r') c='\r';
                else if(c!='\\'&&c!='"'&&c!='\''){j->err=1;break;}
            } else if(c=='\n'||c=='\r'||c==0){j->err=1;break;}
            if(n>=JS_STR-1){j->err=1;break;} v.text[n++]=(char)c;
        }
        v.text[n]=0; if(js_peek(j)!=q)j->err=1;else ++j->p; return v;
    }
    if(js_digit(c)) {
        while(js_digit(js_peek(j))) {
            int d=*j->p++-'0';
            if(v.num>(1000000000-d)/10){j->err=1;return v;}
            v.num=v.num*10+d;
        }
        return v;
    }
    if(js_id(c)) {
        char name[32]; int k;
        js_name(j,name); k=js_find(name);
        if(k<0) j->err=1; else v=js_vars[k].value;
    } else j->err=1;
    return v;
}
static js_value js_bin(js_parser *j,js_value a,js_value b,int op) {
    if(op=='+' && (a.str||b.str)){
        js_text(&a);js_text(&b);
        if(w_len(a.text)+w_len(b.text)>=JS_STR) j->err=1;
        else w_cat(a.text,b.text,JS_STR);
        a.str=1;return a;
    }
    if(a.str||b.str){j->err=1;return a;}
    if(op=='+') a.num+=b.num;
    else if(op=='-') a.num-=b.num;
    else if(op=='*'){
        int x=a.num<0?-a.num:a.num,y=b.num<0?-b.num:b.num;
        if(y && x>1000000000/y){j->err=1;return a;} a.num*=b.num;
    } else {
        /* This subset represents integers only: reject fractional division. */
        if(!b.num || (op=='/' && a.num%b.num)){j->err=1;return a;}
        if(op=='/')a.num/=b.num;else a.num%=b.num;
    }
    if(a.num>1000000000||a.num<-1000000000) j->err=1;
    return a;
}
static js_value js_product(js_parser *j) {
    js_value v=js_atom(j);
    while(!j->err){
        int c; js_value b; js_ws(j);c=js_peek(j);
        if(c!='*'&&c!='/'&&c!='%')break;
        ++j->p;b=js_atom(j);v=js_bin(j,v,b,c);
    }
    return v;
}
static js_value js_expr(js_parser *j) {
    js_value v=js_product(j);
    while(!j->err){
        int c; js_value b; js_ws(j);c=js_peek(j);
        if(c!='+'&&c!='-')break;
        ++j->p;b=js_product(j);v=js_bin(j,v,b,c);
    }
    return v;
}
/* Require a semicolon, or the very end of this script. No ASI emulation. */
static void js_finish(js_parser *j) {
    if(js_take(j,';'))return;
    if(j->p!=j->end)j->err=1;
}
static int js_run(const char *p,int len) {
    js_parser j; int statements=0;
    if(len<0||len>JS_LIMIT){++js_bad;return 0;}
    j.p=p;j.end=p+len;j.err=0;j.depth=0;
    js_ws(&j);
    while(j.p<j.end && !j.err && statements++<128) {
        char name[32],member[32]; js_value v; int k,decl=0,immutable=0;
        if(js_take(&j,';'))continue;
        js_name(&j,name);
        if(w_eq(name,"document")){
            js_need(&j,'.');js_name(&j,member);
            if(w_eq(member,"title")){
                js_need(&j,'=');v=js_expr(&j);js_finish(&j);
                if(!j.err)w_cpy(s_title,js_text(&v),sizeof s_title);
            } else if(w_eq(member,"write")||w_eq(member,"writeln")){
                const char *s;
                js_need(&j,'(');v=js_expr(&j);js_need(&j,')');js_finish(&j);
                if(!j.err){
                    s=js_text(&v);
                    while(*s)text_char((unsigned char)*s++);
                    if(w_eq(member,"writeln")){flush_text();lay_br();}
                }
            } else j.err=1;
        } else {
            if(w_eq(name,"var")||w_eq(name,"let")||w_eq(name,"const")){
                decl=1;immutable=w_eq(name,"const");js_name(&j,name);
            }
            if(w_eq(name,"document")||w_eq(name,"window"))j.err=1;
            k=js_find(name);
            if((!decl&&k<0)||(k>=0&&(js_vars[k].immutable||immutable)))j.err=1;
            js_need(&j,'=');v=js_expr(&j);js_finish(&j);
            if(!j.err){
                if(k<0){
                    if(js_nv==JS_VARS){j.err=1;break;}
                    k=js_nv++;js_vars[k].immutable=immutable;w_cpy(js_vars[k].name,name,sizeof js_vars[k].name);
                }
                js_vars[k].value=v;
            }
        }
        js_ws(&j);
    }
    if(j.err||j.p!=j.end){++js_bad;return 0;}
    ++js_ok;return 1;
}
