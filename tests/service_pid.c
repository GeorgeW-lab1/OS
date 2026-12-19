#include "../bochs_drivers.h"
void _start(void){
    unsigned int pid=kgetpid();char b[10];unsigned n=0;
    kputs("Actual guest PID ");
    do{b[n++]=(char)('0'+pid%10);pid/=10;}while(pid);
    while(n)kputc(b[--n]);kputs("\n");kexit(0);
    for(;;)__asm__ volatile("hlt");
}
