    .section .text.start
    .globl _start
    .extern main
    .extern user_exit

_start:
    call main
    mv a0, a0
    call user_exit
1:
    j 1b