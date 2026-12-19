    .text
    .globl rtos_service_switch
    .type rtos_service_switch,@function
rtos_service_switch:
    movl 4(%esp),%eax
    movl 8(%esp),%edx
    movl %esp,0(%eax)
    movl %ebp,4(%eax)
    movl %ebx,8(%eax)
    movl %esi,12(%eax)
    movl %edi,16(%eax)
    fnsave 20(%eax)
    fwait
    frstor 20(%edx)
    movl 4(%edx),%ebp
    movl 8(%edx),%ebx
    movl 12(%edx),%esi
    movl 16(%edx),%edi
    movl 0(%edx),%esp
    ret
    .size rtos_service_switch,.-rtos_service_switch
    .section .note.GNU-stack,"",@progbits
