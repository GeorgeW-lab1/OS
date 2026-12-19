#pragma once
// Explicit fatal-call boundary. Not a host CPU fault recovery mechanism.
extern "C" int _setjmp(void*) __attribute__((returns_twice));
extern "C" void longjmp(void*,int) __attribute__((noreturn));
struct ServiceFaultBoundary {unsigned int jmp[64];volatile int code;};
static ServiceFaultBoundary* g_service_fault=nullptr;
extern "C" int rtos_subordinate_fault(int code) {
    if(!g_service_fault)return 0;
    g_service_fault->code=code?code:-1;
    longjmp(g_service_fault->jmp,1);
}
static int guarded_service_call(int (*fn)(void*),void* arg) {
    if(g_service_fault)return -1;
    ServiceFaultBoundary b{};g_service_fault=&b;
    if(_setjmp(b.jmp)!=0){g_service_fault=nullptr;return b.code?b.code:-1;}
    int rc=fn(arg);g_service_fault=nullptr;return rc;
}
