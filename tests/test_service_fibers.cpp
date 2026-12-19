// No Linux C library or i386 multilib package needed. Exit status is test result.
#include <stdint.h>
#include <stddef.h>
extern "C" void* memset(void* p,int c,size_t n){auto* s=(unsigned char*)p;while(n--)*s++=(unsigned char)c;return p;}
static uint64_t fake_now=1;
static uint64_t net_rdtsc(){return fake_now;}
#include "../services/fault_boundary.h"
#include "../services/fiber.h"
static ServiceFiber a,b;
static int progress_a,progress_b;
static int work_a(void*) {
    volatile int local=73;
    progress_a=1;service_fiber_yield();
    if(local!=73||!g_service_fault)return -5;
    progress_a=2;rtos_service_checkpoint();
    if(local!=73||!g_service_fault)return -6;
    return 123;
}
static int work_b(void*) {
    progress_b=1;service_fiber_yield();
    progress_b=2;rtos_subordinate_fault(-201);
    return 77;
}
static int tests(){
    asm volatile("fninit");
    service_fiber_init(a,work_a,nullptr);service_fiber_init(b,work_b,nullptr);
    service_fiber_resume(a,1);if(progress_a!=1||a.done||g_service_fault||g_current_fiber)return 1;
    service_fiber_resume(b,1);if(progress_b!=1||b.done||g_service_fault||g_current_fiber)return 2;
    service_fiber_resume(a,1);if(progress_a!=2||a.done||g_service_fault||g_current_fiber)return 3;
    service_fiber_resume(b,1);if(!b.done||b.result!=-201||g_service_fault||g_current_fiber)return 4;
    service_fiber_resume(a,1);if(!a.done||a.result!=123||g_service_fault||g_current_fiber)return 5;
    if(rtos_subordinate_fault(-9)!=0)return 6;
    return 0;
}
extern "C" __attribute__((noreturn)) void _start(){
    int rc=tests();
    asm volatile("int $0x80"::"a"(1),"b"(rc):"memory");
    for(;;){}
}
