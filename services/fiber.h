#pragma once
// i386 cooperative stack switch. All yields are explicit safe checkpoints;
// no interrupts, threads, or reentry of backend global state. Preserve x87
// state as well as cdecl callee-saved registers (kernel is built without SSE).
struct ServiceContext {uint32_t esp,ebp,ebx,esi,edi;alignas(4) unsigned char fpu[108];};
static_assert(offsetof(ServiceContext,fpu)==20,"assembly context layout");
extern "C" void rtos_service_switch(ServiceContext*,ServiceContext*);
struct ServiceFiber {
    ServiceContext context={};
    ServiceFaultBoundary* boundary=nullptr;
    int(*entry)(void*)=nullptr;void* arg=nullptr;
    bool done=false;int result=0;
    alignas(16) unsigned char stack[192*1024];
};
static ServiceContext g_scheduler_context;
static ServiceFiber* g_current_fiber=nullptr;
static uint64_t g_fiber_deadline=0;
static void service_fiber_yield() {
    ServiceFiber* f=g_current_fiber;if(!f)return;
    f->boundary=g_service_fault;g_service_fault=nullptr;g_current_fiber=nullptr;
    rtos_service_switch(&f->context,&g_scheduler_context);
}
static void service_fiber_entry() {
    ServiceFiber* f=g_current_fiber;
    f->result=guarded_service_call(f->entry,f->arg);f->done=true;
    service_fiber_yield();
    // Completed context is never resumed.
    for(;;)asm volatile("pause");
}
static void service_fiber_init(ServiceFiber& f,int(*fn)(void*),void* arg) {
    f.entry=fn;f.arg=arg;f.done=false;f.result=0;f.boundary=nullptr;
    memset(&f.context,0,sizeof f.context);
    // Capture a valid x87 image without changing the caller's FP state.
    asm volatile("fnsave %0; fwait; frstor %0":"=m"(f.context.fpu)::"memory");
    uint32_t* sp=(uint32_t*)(f.stack+sizeof f.stack);
    *--sp=0;*--sp=(uint32_t)(uintptr_t)service_fiber_entry;
    f.context.esp=(uint32_t)(uintptr_t)sp;
}
static void service_fiber_resume(ServiceFiber& f,uint64_t end) {
    if(f.done||g_current_fiber||g_service_fault)return;
    g_fiber_deadline=end;g_current_fiber=&f;g_service_fault=f.boundary;
    rtos_service_switch(&g_scheduler_context,&f.context);
}
extern "C" void rtos_service_checkpoint() {
    if(g_current_fiber && net_rdtsc()>=g_fiber_deadline) service_fiber_yield();
}
