@ 32-bit integer division: what GCC calls for / and % (the ARM7TDMI has no
@ divide instruction). libgcc's routines for this processor are ARM code,
@ which from ROM is the slowest code there is (every instruction two reads
@ of the cartridge): about 670 cycles a division. These are Thumb code, one
@ read an instruction, with a step per quotient bit written out 32 times and
@ entered at the first bit the quotient can have: about 200 cycles for a
@ quotient below 256, 300 below 65,536, and no IWRAM. Linked into every ROM
@ with libc.c (serval_libc), so every division in the game, the engine and
@ Maxmod comes here.
@
@ The run-time ABI's names (ARM IHI 0043):
@   __aeabi_uidiv, __aeabi_uidivmod   r0 / r1 unsigned: quotient r0, remainder r1
@   __aeabi_idiv, __aeabi_idivmod     signed, truncating: quotient r0, remainder
@                                     r1 with the dividend's sign
@ Dividing by zero gives what libgcc's give, without a trap: the largest
@ quotient of the dividend's sign (0 for 0 / 0), remainder 0.
@ INT_MIN / -1 is INT_MIN, as it is there.

    .syntax unified
    .cpu arm7tdmi
    .thumb
    .section .text.serval_divide, "ax", %progbits
    .align 1

@ One bit of the quotient: if the dividend's bits from k up hold the divisor,
@ take the divisor at bit k away (it fits: nothing is shifted out). The carry
@ is the bit either way (clear from the compare that branched, set by a
@ subtraction that didn't borrow), shifted into the quotient.
.macro quotient_bit k
    lsrs    r2, r0, #\k
    cmp     r2, r1
    bcc     1f
    lsls    r2, r1, #\k
    subs    r0, r0, r2
1:  adcs    r3, r3
.endm

.Lunsigned_by_zero:                 @ r1 is 0: the remainder
    cmp     r0, #0
    beq     1f
    mvns    r0, r1                  @ 0xFFFFFFFF
1:  bx      lr

    .global __aeabi_uidiv
    .global __aeabi_uidivmod
    .type   __aeabi_uidiv, %function
    .type   __aeabi_uidivmod, %function
    .thumb_func
__aeabi_uidiv:
    .thumb_func
__aeabi_uidivmod:
    cmp     r1, #0
    beq     .Lunsigned_by_zero
    @ Falls through.

@ r0 / r1, r1 not 0: quotient r0, remainder r1. Uses r2 and r3.
    .thumb_func
.Ldivide:
    movs    r3, #0
    @ The quotient is below 2^k if the dividend's bits from k up are less
    @ than the divisor: its higher bits are skipped. Small quotients first,
    @ the usual ones. (The steps are out of a conditional branch's reach.)
    lsrs    r2, r0, #8
    cmp     r2, r1
    bhs     1f
    b       .Lfrom_bit_7
1:  lsrs    r2, r0, #16
    cmp     r2, r1
    bhs     2f
    b       .Lfrom_bit_15
2:  lsrs    r2, r0, #24
    cmp     r2, r1
    bhs     .Lfrom_bit_31
    b       .Lfrom_bit_23

.Lfrom_bit_31:
    .irp    k, 31, 30, 29, 28, 27, 26, 25, 24
    quotient_bit \k
    .endr
.Lfrom_bit_23:
    .irp    k, 23, 22, 21, 20, 19, 18, 17, 16
    quotient_bit \k
    .endr
.Lfrom_bit_15:
    .irp    k, 15, 14, 13, 12, 11, 10, 9, 8
    quotient_bit \k
    .endr
.Lfrom_bit_7:
    .irp    k, 7, 6, 5, 4, 3, 2, 1
    quotient_bit \k
    .endr
    cmp     r0, r1
    bcc     1f
    subs    r0, r0, r1
1:  adcs    r3, r3
    movs    r1, r0
    movs    r0, r3
    bx      lr

    .global __aeabi_idiv
    .global __aeabi_idivmod
    .type   __aeabi_idiv, %function
    .type   __aeabi_idivmod, %function
    .thumb_func
__aeabi_idiv:
    .thumb_func
__aeabi_idivmod:
    cmp     r1, #0
    beq     .Lsigned_by_zero
    push    {r4, r5, lr}
    asrs    r4, r0, #31             @ the dividend's sign, as 0 or -1: the remainder's
    eors    r0, r4
    subs    r0, r0, r4              @ |dividend| (0x80000000 for INT_MIN, unsigned)
    asrs    r5, r1, #31
    eors    r1, r5
    subs    r1, r1, r5              @ |divisor|
    eors    r5, r4                  @ the quotient's sign
    bl      .Ldivide
    eors    r0, r5
    subs    r0, r0, r5
    eors    r1, r4
    subs    r1, r1, r4
    pop     {r4, r5}
    pop     {r2}
    bx      r2                      @ (the caller may be ARM code)

.Lsigned_by_zero:                   @ r1 is 0: the remainder
    cmp     r0, #0
    beq     1f
    asrs    r2, r0, #31
    movs    r0, #1
    lsls    r0, r0, #31
    subs    r0, #1                  @ 0x7FFFFFFF
    subs    r0, r0, r2              @ or 0x80000000 for a negative dividend
1:  bx      lr

    .size   __aeabi_uidiv, . - __aeabi_uidiv
