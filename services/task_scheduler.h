#pragma once
// Freestanding, single-threaded scheduler. Tasks yield only at declared
// boundaries; no reentrant dispatch, no unbounded dynamic allocations.
#include <stdint.h>
#include <stddef.h>
enum TaskKind { TASK_CORE, TASK_BOCHS, TASK_TVM_RUN, TASK_TVM_EXEC, TASK_COMPILER, TASK_IO };
enum TaskState { TASK_READY, TASK_RUNNING, TASK_WAITING, TASK_PAUSED, TASK_EXITED, TASK_FAILED, TASK_KILLED, TASK_HALTED };
struct TaskResult {
    TaskState state;
    int code;
};
struct TaskRecord {
    uint32_t pid=0;
    TaskKind kind=TASK_CORE;
    TaskState state=TASK_EXITED, before_pause=TASK_READY;
    bool background=false, essential=false, locked=false;
    int slot=-1, exit_code=0;
    uint32_t dispatches=0;
    uint64_t ticks=0;
    char name[64]={};
    char log[1536]={};
    unsigned log_head=0, log_size=0, log_lost=0;
    bool (*ready)(void*)=nullptr;
    TaskResult (*step)(void*,unsigned)=nullptr;
    void (*cleanup)(void*,TaskState,int)=nullptr;
    void* ctx=nullptr;
};
static inline bool task_terminal(TaskState s) {
    return s==TASK_EXITED||s==TASK_FAILED||s==TASK_KILLED||s==TASK_HALTED;
}
static inline const char* task_state_name(TaskState s) {
    switch(s){case TASK_READY:return "Ready";case TASK_RUNNING:return "Running";case TASK_WAITING:return "Waiting";case TASK_PAUSED:return "Paused";case TASK_EXITED:return "Exited";case TASK_FAILED:return "Failed";case TASK_KILLED:return "Killed";case TASK_HALTED:return "Halted";}return "?";
}
static inline const char* task_kind_name(TaskKind k) {
    switch(k){case TASK_CORE:return "Service";case TASK_BOCHS:return "Bochs";case TASK_TVM_RUN:return "TinyVM";case TASK_TVM_EXEC:return "TinyVM";case TASK_COMPILER:return "Compiler";case TASK_IO:return "I/O";}return "?";
}
class TaskScheduler {
public:
    static constexpr unsigned CAP=32;
    TaskRecord records[CAP]={};
    uint32_t next_pid=1;unsigned cursor=0;bool dispatching=false;
    uint32_t current_pid=0;
    uint64_t (*clock)()=nullptr;
    TaskRecord* find(uint32_t pid){if(!pid)return nullptr;for(auto& t:records)if(t.pid==pid)return &t;return nullptr;}
    TaskRecord* by_slot(TaskKind k,int slot){for(auto& t:records)if(t.pid&&t.kind==k&&t.slot==slot&&!task_terminal(t.state))return &t;return nullptr;}
    uint32_t create(TaskKind kind,int slot,const char* name,bool bg,bool essential,void* ctx,
                    TaskResult(*step)(void*,unsigned),bool(*ready)(void*)=nullptr,void(*clean)(void*,TaskState,int)=nullptr) {
        if(!step||by_slot(kind,slot))return 0;
        TaskRecord* t=nullptr;
        for(auto& r:records)if(!r.pid){t=&r;break;}
        if(!t) for(auto& r:records)if(task_terminal(r.state)&&(!t||r.pid<t->pid))t=&r;
        if(!t)return 0;
        // A PID is never reused within one boot, even after history eviction.
        // Exhaustion fails closed rather than allowing a stale PID to kill another task.
        if(!next_pid)return 0;
        *t=TaskRecord();t->pid=next_pid++;t->kind=kind;t->slot=slot;t->state=TASK_READY;
        t->background=bg;t->essential=essential;t->ctx=ctx;t->step=step;t->ready=ready;t->cleanup=clean;
        unsigned i=0;if(name)while(name[i]&&i<sizeof(t->name)-1){t->name[i]=name[i];++i;}
        return t->pid;
    }
    void append(uint32_t pid,const char* s,size_t n){TaskRecord* t=find(pid);if(!t||!s)return;
        while(n--){char c=*s++;if(t->log_size<sizeof t->log)t->log_size++;else t->log_lost++;
            t->log[t->log_head]=c;t->log_head=(t->log_head+1)%sizeof t->log;}
    }
    bool finish(uint32_t pid,TaskState state,int code,bool internal=false){TaskRecord* t=find(pid);
        if(!t||task_terminal(t->state)||!task_terminal(state)||t->essential||(!internal&&t->locked)||(dispatching&&pid==current_pid))return false;
        t->state=state;t->exit_code=code;t->locked=false;
        auto clean=t->cleanup;void* ctx=t->ctx;t->cleanup=nullptr;t->step=nullptr;t->ready=nullptr;t->ctx=nullptr;
        if(clean)clean(ctx,state,code);
        return true;
    }
    bool pause(uint32_t pid){TaskRecord* t=find(pid);if(!t||t->essential||t->locked||task_terminal(t->state)||t->state==TASK_RUNNING||t->state==TASK_PAUSED)return false;
        t->before_pause=t->state;t->state=TASK_PAUSED;return true;}
    bool resume(uint32_t pid){TaskRecord* t=find(pid);if(!t||t->state!=TASK_PAUSED)return false;
        t->state=t->before_pause;return true;}
    bool runnable(TaskRecord& t){if(!t.pid||t.essential||task_terminal(t.state)||t.state==TASK_PAUSED||t.state==TASK_RUNNING)return false;
        // Wait for an explicit ready predicate, not a busy spin.
        if(t.state==TASK_WAITING){if(!t.ready||!t.ready(t.ctx))return false;t.state=TASK_READY;}
        else if(t.ready&&!t.ready(t.ctx)){t.state=TASK_WAITING;return false;}
        return true;
    }
    bool run_one(unsigned budget){
        if(dispatching)return false;
        for(unsigned i=0;i<CAP;i++){unsigned n=(cursor+i)%CAP;auto& t=records[n];if(!runnable(t))continue;
            cursor=(n+1)%CAP;t.state=TASK_RUNNING;dispatching=true;current_pid=t.pid;
            uint64_t start=clock?clock():0;
            TaskResult result=t.step(t.ctx,budget);
            if(clock)t.ticks+=clock()-start;
            t.dispatches++;dispatching=false;current_pid=0;
            if(task_terminal(result.state)){finish(t.pid,result.state,result.code,true);}
            else t.state=result.state==TASK_WAITING?TASK_WAITING:TASK_READY;
            return true;
        }return false;
    }
    // Essential services have a dedicated heartbeat, not normal round robin.
    // They cannot be killed, paused, or occupy an ordinary guest quantum.
    bool heartbeat(uint32_t pid,unsigned budget){
        TaskRecord* t=find(pid);if(dispatching||!t||!t->essential||!t->step||task_terminal(t->state))return false;
        dispatching=true;current_pid=pid;t->state=TASK_RUNNING;uint64_t start=clock?clock():0;
        TaskResult r=t->step(t->ctx,budget);if(clock)t->ticks+=clock()-start;t->dispatches++;
        dispatching=false;current_pid=0;
        t->state=task_terminal(r.state)?TASK_FAILED:TASK_READY;t->exit_code=r.code;
        return !task_terminal(r.state);
    }
};
