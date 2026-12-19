#include <cassert>
#include <cstring>
#include <cstdio>
#include "../services/kernel_format.h"
#include "../services/task_scheduler.h"
static int fmt(char* b,size_t s,const char* f,...){
    va_list a;va_start(a,f);int result=kernel_vsnprintf(b,s,f,a);va_end(a);return result;
}
static TaskResult step(void*,unsigned){return {TASK_READY,0};}
int main(){
    char b[128];
    fmt(b,sizeof b,"PID %u %s %d",4294967295u,"Halted",-254);
    assert(!strcmp(b,"PID 4294967295 Halted -254"));
    fmt(b,sizeof b,"%u %u %02u %08x %d %% %c",0u,1234567890u,7u,0xabcdu,(-2147483647-1),'A');
    assert(!strcmp(b,"0 1234567890 07 0000abcd -2147483648 % A"));
    assert(fmt(b,5,"PID %u",1234u)==8&&!strcmp(b,"PID "));
    assert(fmt(nullptr,0,"%u",4294967295u)==10);
    fmt(b,sizeof b,"%u",(unsigned)2147483648u);assert(!strcmp(b,"2147483648"));
    TaskScheduler s;
    auto p=s.create(TASK_BOCHS,0,"first",true,false,nullptr,step);
    assert(p==1&&s.finish(p,TASK_EXITED,0));
    auto q=s.create(TASK_BOCHS,0,"replacement",true,false,nullptr,step);
    assert(q==2&&s.by_slot(TASK_BOCHS,0)->pid==q&&!s.finish(p,TASK_KILLED,-9));
    s.next_pid=0xffffffffu;
    auto last=s.create(TASK_COMPILER,0,"max",true,false,nullptr,step);
    assert(last==0xffffffffu&&!s.create(TASK_IO,0,"no reuse",true,false,nullptr,step));
    puts("PID formatting: decimal uint32, mixed varargs, truncation, signed exit, slot reuse, and exhaustion PASS");
}
