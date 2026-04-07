    .section .text.entry
    .globl _start
    .globl _stack_top
    .extern __bss_start
    .extern __bss_end
    .extern kernel_main

_start:
    la sp, _stack_top

    la t0, __bss_start
    la t1, __bss_end
1:
    bgeu t0, t1, 2f
    sd zero, 0(t0)
    addi t0, t0, 8
    j 1b

2:
    call kernel_main

3:
    wfi
    j 3b

    .section .bss.stack, "aw", @nobits
    .align 16
    .globl _stack_bottom
_stack_bottom:
    .space 16384
_stack_top:
