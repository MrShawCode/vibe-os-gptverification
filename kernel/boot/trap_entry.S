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
    .equ TF_SIZE,   288
    .equ SSTATUS_SPP, 0x100

    .section .text.trap, "ax"
    .balign 4
    .globl trap_entry
    .extern trap_dispatch

trap_entry:
    csrrw t0, sscratch, t0
    beqz t0, .Lfrom_kernel

    mv t1, sp
    addi sp, t0, -TF_SIZE
    sd ra, TF_RA(sp)
    sd t1, TF_SP(sp)
    sd gp, TF_GP(sp)
    sd tp, TF_TP(sp)
    csrr t0, sscratch
    sd t0, TF_T0(sp)
    sd t1, TF_T1(sp)
    sd t2, TF_T2(sp)
    sd s0, TF_S0(sp)
    sd s1, TF_S1(sp)
    sd a0, TF_A0(sp)
    sd a1, TF_A1(sp)
    sd a2, TF_A2(sp)
    sd a3, TF_A3(sp)
    sd a4, TF_A4(sp)
    sd a5, TF_A5(sp)
    sd a6, TF_A6(sp)
    sd a7, TF_A7(sp)
    sd s2, TF_S2(sp)
    sd s3, TF_S3(sp)
    sd s4, TF_S4(sp)
    sd s5, TF_S5(sp)
    sd s6, TF_S6(sp)
    sd s7, TF_S7(sp)
    sd s8, TF_S8(sp)
    sd s9, TF_S9(sp)
    sd s10, TF_S10(sp)
    sd s11, TF_S11(sp)
    sd t3, TF_T3(sp)
    sd t4, TF_T4(sp)
    sd t5, TF_T5(sp)
    sd t6, TF_T6(sp)
    j .Lsave_csrs

.Lfrom_kernel:
    addi sp, sp, -TF_SIZE
    sd ra, TF_RA(sp)
    addi t1, sp, TF_SIZE
    sd t1, TF_SP(sp)
    sd gp, TF_GP(sp)
    sd tp, TF_TP(sp)
    csrr t0, sscratch
    sd t0, TF_T0(sp)
    sd t1, TF_T1(sp)
    sd t2, TF_T2(sp)
    sd s0, TF_S0(sp)
    sd s1, TF_S1(sp)
    sd a0, TF_A0(sp)
    sd a1, TF_A1(sp)
    sd a2, TF_A2(sp)
    sd a3, TF_A3(sp)
    sd a4, TF_A4(sp)
    sd a5, TF_A5(sp)
    sd a6, TF_A6(sp)
    sd a7, TF_A7(sp)
    sd s2, TF_S2(sp)
    sd s3, TF_S3(sp)
    sd s4, TF_S4(sp)
    sd s5, TF_S5(sp)
    sd s6, TF_S6(sp)
    sd s7, TF_S7(sp)
    sd s8, TF_S8(sp)
    sd s9, TF_S9(sp)
    sd s10, TF_S10(sp)
    sd s11, TF_S11(sp)
    sd t3, TF_T3(sp)
    sd t4, TF_T4(sp)
    sd t5, TF_T5(sp)
    sd t6, TF_T6(sp)

.Lsave_csrs:
    csrr t0, sstatus
    sd t0, TF_SSTATUS(sp)
    csrr t0, sepc
    sd t0, TF_SEPC(sp)
    csrr t0, scause
    sd t0, TF_SCAUSE(sp)
    csrr t0, stval
    sd t0, TF_STVAL(sp)

    mv a0, sp
    call trap_dispatch

    ld t0, TF_SSTATUS(sp)
    andi t1, t0, SSTATUS_SPP
    mv t5, sp
    bnez t1, .Lresume_supervisor
    addi t1, t5, TF_SIZE
    csrw sscratch, t1
    j .Lrestore_status

.Lresume_supervisor:
    csrw sscratch, zero

.Lrestore_status:
    csrw sstatus, t0
    ld t0, TF_SEPC(t5)
    csrw sepc, t0

    ld ra, TF_RA(t5)
    ld gp, TF_GP(t5)
    ld tp, TF_TP(t5)
    ld t0, TF_T0(t5)
    ld t1, TF_T1(t5)
    ld t2, TF_T2(t5)
    ld s0, TF_S0(t5)
    ld s1, TF_S1(t5)
    ld a0, TF_A0(t5)
    ld a1, TF_A1(t5)
    ld a2, TF_A2(t5)
    ld a3, TF_A3(t5)
    ld a4, TF_A4(t5)
    ld a5, TF_A5(t5)
    ld a6, TF_A6(t5)
    ld a7, TF_A7(t5)
    ld s2, TF_S2(t5)
    ld s3, TF_S3(t5)
    ld s4, TF_S4(t5)
    ld s5, TF_S5(t5)
    ld s6, TF_S6(t5)
    ld s7, TF_S7(t5)
    ld s8, TF_S8(t5)
    ld s9, TF_S9(t5)
    ld s10, TF_S10(t5)
    ld s11, TF_S11(t5)
    ld t3, TF_T3(t5)
    ld t4, TF_T4(t5)

    andi t1, t0, SSTATUS_SPP
    bnez t1, .Lrestore_kernel_sp
    ld sp, TF_SP(t5)
    ld t6, TF_T6(t5)
    ld t5, TF_T5(t5)
    sret

.Lrestore_kernel_sp:
    addi sp, t5, TF_SIZE
    ld t6, TF_T6(t5)
    ld t5, TF_T5(t5)
    sret