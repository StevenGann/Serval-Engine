@ voxel: one column of the view, for the GBA, in ARM code that runs from
@ IWRAM. view.c explains the method and has the same walk in C
@ (walk_plain()), which is what web builds run and what this file must agree
@ with to the pixel: voxel_bench draws its pictures both ways and compares
@ them (CTest voxel_columns_agree).
@
@ Why by hand: the walk has more live values than the processor has
@ registers, and the compiler's choice of which to keep in memory costs a
@ third of a picture. Here the walk's eleven are in registers for a whole
@ column:
@   r0, r1    x, y: where the ray is (a Place each)
@   r2, r3    what a step adds to them
@   r4        the step's two numbers in view.c's `project`
@   r5        the map the run reads
@   r6        the column's buffer (view.c's `line`)
@   r7        top: the rows from here down are drawn
@   r8        where the run's steps end in `project`
@   r9        the run's fog table
@   r10-r12, lr  scratch
@ A place where nothing shows is 12 instructions, 22 cycles, 6 of them the
@ read of the cartridge. A span of one to three pixels is 7 more: three
@ stores, always three, of which the ones above the span are drawn over
@ later like everything above `top` (so the buffer has a word to spare in
@ front of it, for a span at the top of the screen).
@
@ void voxel_column(Ray* ray, u8* rows);
@ Walks ray->band and the runs after it, up to the one of no steps that ends
@ them, fills what is left above with the sky's color 0 and copies the
@ column's 160 bytes to ray->out, video memory, a word at a time. Leaves
@ `top` as it was at the pair's run in ray->pair_top.

    .syntax unified
    .cpu arm7tdmi
    .arm
    .section .iwram.text.voxel_column, "ax", %progbits
    .align 2

@ view.c's Ray.
    .equ RAY_STEP, 16
    .equ RAY_TOP, 20
    .equ RAY_BAND, 24
    .equ RAY_CELL_X, 28
    .equ RAY_CELL_Y, 32
    .equ RAY_HALF_X, 36
    .equ RAY_HALF_Y, 40
    .equ RAY_PAIR_TOP, 44
    .equ RAY_OUT, 48

@ On the stack: the Ray, and the next run (a Band, 8 bytes: its fog table,
@ then its steps, `longer`, `half` and `map` a byte each).
    .equ FRAME_RAY, 0
    .equ FRAME_BAND, 4

@ One place: the cell there, its row, and the column down from that row if
@ it shows above what is drawn. The map's cells are 1 << \coarser cells wide.
@ \fog: 1 to take the color through the run's fog table.
.macro place coarser, fog
    mov     r10, r1, lsr #(22 + \coarser)
    mov     r11, r0, lsr #(22 + \coarser)
    orr     r10, r11, r10, lsl #(10 - \coarser)
    add     r10, r5, r10, lsl #1
    ldrh    r10, [r10]                  @ the cell: color, height
    ldmia   r4!, {r11, r12}
    and     lr, r10, #255
    mla     r11, r12, lr, r11           @ its row, 16 fraction bits
    add     r0, r0, r2
    add     r1, r1, r3
    cmp     r7, r11, asr #16
    ble     1f
    rsb     r12, r7, r11, asr #16       @ row - top
    cmn     r12, #3
    .if \fog
    bllt    .Llong_fog                  @ more than 3 pixels: comes back at 2
    ldrb    r10, [r9, r10, lsr #8]
    .else
    bllt    .Llong
    mov     r10, r10, lsr #8
    .endif
    add     r12, r6, r7
    strb    r10, [r12, #-1]
    strb    r10, [r12, #-2]
    strb    r10, [r12, #-3]
    movs    r7, r11, asr #16
2:  ble     .Lfull                      @ row 0 (or above it): nothing left
1:
.endm
    .equ LONG_RETURN, 24                @ from the instruction after bllt to 2

@ A run's places, four to a turn, entered part of the way into the first
@ turn when the run is not a multiple of four long.
.macro places name, coarser, fog
\name\()_0:
    place   \coarser, \fog
\name\()_3:
    place   \coarser, \fog
\name\()_2:
    place   \coarser, \fog
\name\()_1:
    place   \coarser, \fog
    cmp     r4, r8
    blo     \name\()_0
    b       .Lband
.endm

    .global voxel_column
    .type   voxel_column, %function
voxel_column:
    push    {r4-r11, lr}
    mov     r6, r1
    ldr     r12, [r0, #RAY_BAND]
    ldr     r4, [r0, #RAY_STEP]
    ldr     r7, [r0, #RAY_TOP]
    push    {r0, r12}                   @ FRAME_RAY, FRAME_BAND
    ldmia   r0, {r0-r3}                 @ x, y and their steps
    cmp     r7, #0
    beq     .Lfull                      @ the pair's left column filled it

.Lband:
    ldr     r12, [sp, #FRAME_BAND]
    ldmia   r12!, {r9, r10}             @ the fog; steps, longer, half, map
    str     r12, [sp, #FRAME_BAND]
    ands    r11, r10, #255
    beq     .Lsky                       @ no steps: the end
    add     r8, r4, r11, lsl #3
    @ Most runs differ from the one before by their fog alone: one test
    @ for longer steps, the right column's half step and the pair's run
    @ (bit 7 of `map`).
    mov     lr, r10, lsr #8
    bics    lr, lr, #0x030000
    bne     .Lchange
.Lwalk:
    and     lr, r10, #0x03000000        @ the map
    adr     r12, .Lmaps
    ldr     r5, [r12, lr, lsr #22]
    and     r11, r10, #3                @ and how far into a turn of four
    orr     r11, r11, lr, lsr #22
    ldr     pc, [pc, r11, lsl #2]
    .word   0                           @ (the table starts two words after the jump)
    .word   .Lfull_map_0, .Lfull_map_1, .Lfull_map_2, .Lfull_map_3
    .word   .Lhalf_map_0, .Lhalf_map_1, .Lhalf_map_2, .Lhalf_map_3
    .word   .Lquarter_map_0, .Lquarter_map_1, .Lquarter_map_2, .Lquarter_map_3
.Lmaps:
    .word   terrain_map, terrain_map_half, terrain_map_quarter

.Lchange:
    ldr     r12, [sp, #FRAME_RAY]
    tst     r10, #0x80000000
    strne   r7, [r12, #RAY_PAIR_TOP]
    mov     lr, r10, lsr #8
    ands    lr, lr, #255                @ longer
    beq     1f
    ldr     r11, [r12, #RAY_CELL_X]
    mla     r2, r11, lr, r2
    ldr     r11, [r12, #RAY_CELL_Y]
    mla     r3, r11, lr, r3
1:  mov     lr, r10, lsr #16
    ands    lr, lr, #255                @ half
    beq     .Lwalk
    ldr     r11, [r12, #RAY_HALF_X]
    mla     r0, r11, lr, r0
    ldr     r11, [r12, #RAY_HALF_Y]
    mla     r1, r11, lr, r1
    b       .Lwalk

    places  .Lfull_map, 0, 0
    places  .Lhalf_map, 1, 1
    places  .Lquarter_map, 2, 1

@ A span of more than three pixels, in color r10 >> 8 (through the fog):
@ from row r11 >> 16, or 0 if that is above the screen, down to r7. Bytes
@ down to a word's edge, then words, which may start up to three bytes
@ above the span (drawn over later). Leaves the span's first row in r7 and
@ returns into the place it came from with the flags for it.
.Llong_fog:
    ldrb    r10, [r9, r10, lsr #8]
    b       1f
.Llong:
    mov     r10, r10, lsr #8
1:  movs    r11, r11, asr #16
    movmi   r11, #0
    add     r12, r6, r7                 @ the span's end
    add     r7, r6, r11                 @ and start
2:  tst     r12, #3
    beq     3f
    strb    r10, [r12, #-1]!
    cmp     r12, r7
    bhi     2b
    b       5f
3:  orr     r10, r10, r10, lsl #8
    orr     r10, r10, r10, lsl #16
4:  str     r10, [r12, #-4]!
    cmp     r12, r7
    bhi     4b
5:  subs    r7, r7, r6                  @ top = the row; "le" if it is 0
    add     pc, lr, #LONG_RETURN

@ The sky over it: color 0, through which the backdrop shows. r7 is not 0.
.Lsky:
    add     r12, r6, r7
    mov     r10, #0
1:  tst     r12, #3
    beq     2f
    strb    r10, [r12, #-1]!
    cmp     r12, r6
    bhi     1b
    b       .Lfull
2:  str     r10, [r12, #-4]!
    cmp     r12, r6
    bhi     2b

@ To the page: 160 bytes, eight words at a time.
.Lfull:
    ldr     r12, [sp, #FRAME_RAY]
    ldr     r12, [r12, #RAY_OUT]
    .rept   5
    ldmia   r6!, {r0-r5, r7, r8}
    stmia   r12!, {r0-r5, r7, r8}
    .endr
    add     sp, sp, #8
    pop     {r4-r11, lr}
    bx      lr

    .size   voxel_column, . - voxel_column
