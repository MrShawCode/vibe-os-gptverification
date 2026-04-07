    .equ TF_RA,       8
    .equ TF_SP,      16
    .equ TF_GP,      24
    .equ TF_TP,      32
    .equ TF_T0,      40
    .equ TF_T1,      48
    .equ TF_T2,      56
    .equ TF_S0,      64
    .equ TF_S1,      72
    .equ TF_A0,      80
    .equ TF_A1,      88
    .equ TF_A2,      96
    .equ TF_A3,     104
    .equ TF_A4,     112
    .equ TF_A5,     120
    .equ TF_A6,     128
    .equ TF_A7,     136
    .equ TF_S2,     144
    .equ TF_S3,     152
    .equ TF_S4,     160
    .equ TF_S5,     168
    .equ TF_S6,     176
    .equ TF_S7,     184
    .equ TF_S8,     192
    .equ TF_S9,     200
    .equ TF_S10,    208
    .equ TF_S11,    216
    .equ TF_T3,     224
    .equ TF_T4,     232
    .equ TF_T5,     240
    .equ TF_T6,     248
    .equ TF_SSTATUS, 256
    .equ TF_SEPC,   264
    .equ TF_SCAUSE, 272
    .equ TF_STVAL,  280

    .section .text, "ax"
    .globl proc_enter_user
proc_enter_user:
    sd ra, TF_RA(a1)
    sd sp, TF_SP(a1)
    sd gp, TF_GP(a1)
    sd tp, TF_TP(a1)
    sd t0, TF_T0(a1)
    sd t1, TF_T1(a1)
    sd t2, TF_T2(a1)
    sd s0, TF_S0(a1)
    sd s1, TF_S1(a1)
    sd a0, TF_A0(a1)
    sd a1, TF_A1(a1)
    sd a2, TF_A2(a1)
    sd a3, TF_A3(a1)
    sd a4, TF_A4(a1)
    sd a5, TF_A5(a1)
    sd a6, TF_A6(a1)
    sd a7, TF_A7(a1)
    sd s2, TF_S2(a1)
    sd s3, TF_S3(a1)
    sd s4, TF_S4(a1)
    sd s5, TF_S5(a1)
    sd s6, TF_S6(a1)
    sd s7, TF_S7(a1)
    sd s8, TF_S8(a1)
    sd s9, TF_S9(a1)
    sd s10, TF_S10(a1)
    sd s11, TF_S11(a1)
    sd t3, TF_T3(a1)
    sd t4, TF_T4(a1)
    sd t5, TF_T5(a1)
    sd t6, TF_T6(a1)

    csrr t0, sstatus
    ori t0, t0, 0x100
    sd t0, TF_SSTATUS(a1)
    la t0, .Lresume_kernel
    sd t0, TF_SEPC(a1)
    sd zero, TF_SCAUSE(a1)
    sd zero, TF_STVAL(a1)

    csrw sscratch, a2

    ld t0, TF_SSTATUS(a0)
    csrw sstatus, t0
    ld t0, TF_SEPC(a0)
    csrw sepc, t0

    ld ra, TF_RA(a0)
    ld sp, TF_SP(a0)
    ld gp, TF_GP(a0)
    ld tp, TF_TP(a0)
    ld t0, TF_T0(a0)
    ld t1, TF_T1(a0)
    ld t2, TF_T2(a0)
    ld s0, TF_S0(a0)
    ld s1, TF_S1(a0)
    ld a1, TF_A1(a0)
    ld a2, TF_A2(a0)
    ld a3, TF_A3(a0)
    ld a4, TF_A4(a0)
    ld a5, TF_A5(a0)
    ld a6, TF_A6(a0)
    ld a7, TF_A7(a0)
    ld s2, TF_S2(a0)
    ld s3, TF_S3(a0)
    ld s4, TF_S4(a0)
    ld s5, TF_S5(a0)
    ld s6, TF_S6(a0)
    ld s7, TF_S7(a0)
    ld s8, TF_S8(a0)
    ld s9, TF_S9(a0)
    ld s10, TF_S10(a0)
    ld s11, TF_S11(a0)
    ld t3, TF_T3(a0)
    ld t4, TF_T4(a0)
    ld t5, TF_T5(a0)
    ld t6, TF_T6(a0)
    ld a0, TF_A0(a0)

    sret

.Lresume_kernel:
    ret