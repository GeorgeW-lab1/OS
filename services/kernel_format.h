#pragma once
#include <stdarg.h>
#include <stddef.h>

// Single formatter for kernel printf and snprintf. Keep the unsigned
// argument consumption identical in both paths, including PID %u.
template<class Emit>
static void kernel_vformat(Emit emit,const char* fmt,va_list& ap) {
    while(*fmt) {
        if(*fmt!='%'){emit(*fmt++);continue;}
        const char* start=fmt++;
        if(!*fmt){emit('%');break;}
        if(*fmt=='%'){emit('%');++fmt;continue;}
        bool zero=false,left=false;
        while(*fmt=='0'||*fmt=='-'){if(*fmt=='0')zero=true;else left=true;++fmt;}
        unsigned width=0;
        while(*fmt>='0'&&*fmt<='9'){if(width<4096){width=width*10+unsigned(*fmt-'0');if(width>4096)width=4096;}++fmt;}
        char spec=*fmt;
        if(!spec){while(start<fmt)emit(*start++);break;}++fmt;
        char tmp[33];const char* str=nullptr;unsigned n=0;bool neg=false;
        if(spec=='d'||spec=='i'||spec=='u'||spec=='x'||spec=='X') {
            unsigned v;
            if(spec=='d'||spec=='i'){int x=va_arg(ap,int);neg=x<0;v=neg?0u-unsigned(x):unsigned(x);}
            else v=va_arg(ap,unsigned);
            const char* digits=spec=='X'?"0123456789ABCDEF":"0123456789abcdef";
            unsigned base=(spec=='x'||spec=='X')?16u:10u;
            char* p=tmp+sizeof(tmp);do{*--p=digits[v%base];v/=base;}while(v);
            n=unsigned(tmp+sizeof(tmp)-p);str=p;
        }else if(spec=='s'){
            str=va_arg(ap,const char*);if(!str)str="(null)";
            while(str[n])++n;
            zero=false;
        }else if(spec=='c'){tmp[0]=char(va_arg(ap,int));str=tmp;n=1;zero=false;}
        else{while(start<fmt)emit(*start++);continue;}
        unsigned total=n+(neg?1u:0u),pad=width>total?width-total:0u;
        if(!left&&!zero)for(unsigned i=0;i<pad;++i)emit(' ');
        if(neg)emit('-');
        if(!left&&zero)for(unsigned i=0;i<pad;++i)emit('0');
        for(unsigned i=0;i<n;++i)emit(str[i]);
        if(left)for(unsigned i=0;i<pad;++i)emit(' ');
    }
}
static int kernel_vsnprintf(char* buffer,size_t size,const char* fmt,va_list& ap) {
    size_t count=0;
    kernel_vformat([&](char c){if(size&&count<size-1)buffer[count]=c;++count;},fmt,ap);
    if(size)buffer[count<size?count:size-1]=0;
    return count>2147483647u?2147483647:int(count);
}
