/* Deliberately no I/O yield or exit, tests the finite single-CPU quantum. */
static volatile unsigned int counter;
void _start(void) {for(;;) counter++;}
