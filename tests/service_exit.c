/* A normal guest exit is distinct from subordinate HLT. */
void _start(void) {
    const char *s="normal guest exit\n";
    while(*s){__asm__ volatile("outb %0,$0xe9"::"a"(*s++));}
    __asm__ volatile("outb %0,$0xe8"::"a"((unsigned char)0));
    for(;;){__asm__ volatile("hlt");}
}
