/* Build as a normal freestanding Bochs guest; HLT has no virtual PIC wakeup. */
void _start(void) {
    const char *s="guest is deliberately halting\n";
    while(*s){__asm__ volatile("outb %0,$0xe9"::"a"(*s++));}
    __asm__ volatile("hlt");
    for(;;){}
}
