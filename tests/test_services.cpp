#include <cassert>
#include <cstdio>
#include <cstring>
#include "../services/task_scheduler.h"
struct Job {int steps=0,clean=0,code=0;bool ready=true;TaskState state=TASK_READY;};
static TaskResult step(void* p,unsigned budget){auto& j=*(Job*)p;j.steps+=budget;return {j.state,j.code};}
static bool ready(void* p){return ((Job*)p)->ready;}
static void clean(void* p,TaskState state,int code){auto& j=*(Job*)p;j.clean++;j.state=state;j.code=code;}
static uint64_t fake_clock(){static uint64_t t=0;return ++t;}
int main(){
    TaskScheduler s;s.clock=fake_clock;Job a,b,c,d;
    auto p=s.create(TASK_BOCHS,0,"spin",true,false,&a,step,ready,clean);
    auto q=s.create(TASK_BOCHS,1,"hlt",true,false,&b,step,ready,clean);
    auto r=s.create(TASK_IO,0,"network",true,false,&c,step,ready,clean);
    auto z=s.create(TASK_CORE,0,"core",true,true,&d,step);
    assert(p&&q&&r&&z&&!s.create(TASK_BOCHS,0,"duplicate",true,false,&a,step));
    b.state=TASK_HALTED;b.code=-254;c.ready=false;
    assert(s.run_one(1)&&a.steps==1);
    assert(s.run_one(1)&&b.clean==1&&s.find(q)->state==TASK_HALTED);
    assert(s.run_one(1)&&a.steps==2&&s.find(r)->state==TASK_WAITING);
    assert(!s.finish(q,TASK_KILLED,-9)&&b.clean==1);
    assert(s.pause(p)&&!s.run_one(1)&&s.resume(p));
    c.ready=true;c.state=TASK_EXITED;
    assert(s.run_one(1)&&c.clean==1&&s.find(r)->state==TASK_EXITED);
    assert(!s.pause(z)&&!s.finish(z,TASK_KILLED,-9)&&s.heartbeat(z,1)&&d.steps==1);
    s.find(p)->locked=true;assert(!s.pause(p)&&!s.finish(p,TASK_KILLED,-9));
    a.state=TASK_FAILED;a.code=-201;assert(s.run_one(1)&&a.clean==1&&a.code==-201);
    auto n=s.create(TASK_BOCHS,0,"replacement",true,false,&a,step,ready,clean);
    assert(n!=p&&s.by_slot(TASK_BOCHS,0)->pid==n&&!s.finish(p,TASK_KILLED,-9));
    char data[1800];memset(data,'X',sizeof data);data[1799]='Z';s.append(n,data,sizeof data);
    auto* rec=s.find(n);assert(rec->log_size==sizeof rec->log&&rec->log_lost==264);
    assert(rec->log[(rec->log_head+sizeof rec->log-1)%sizeof rec->log]=='Z');
    assert(s.finish(n,TASK_KILLED,-9)&&a.clean==2);
    // Recycle bounded history, retain the essential service.
    for(unsigned i=0;i<100;i++){auto pid=s.create(TASK_BOCHS,0,"reuse",true,false,&a,step,ready,clean);assert(pid&&s.finish(pid,TASK_EXITED,0));}
    assert(s.find(z)&&!s.find(p));
    TaskScheduler full;Job jobs[TaskScheduler::CAP];
    for(unsigned i=0;i<TaskScheduler::CAP;i++)assert(full.create(TASK_IO,i,"queued",true,false,&jobs[i],step,ready,clean));
    assert(!full.create(TASK_IO,999,"overflow",true,false,&a,step));
    puts("scheduler: round robin, HLT, wait/wake, pause/resume, protected and locked, cleanup, PID history, log bounds, capacity PASS");
}
