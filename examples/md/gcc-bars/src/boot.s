/*
 * boot.s - The vectors, the header and the start of a C program on the Mega Drive (RIDE51's
 * example, GNU as): the TMSS unlocked, the variables cleared and those with values copied
 * from the ROM (md.ld's symbols), then main. The vertical interrupt counts the frames in
 * `frames`, which C reads.
 */
#define VERSION 0xa10001
#define TMSS    0xa14000

        .section .text.boot
vectors:
        dc.l    0x01000000, _start
        .rept   28
        dc.l    exception
        .endr
        dc.l    vblank, exception
        .rept   32
        dc.l    exception
        .endr

        .ascii  "SEGA MEGA DRIVE "
        .ascii  "(C)RIDE 2026.DEC"
        .ascii  "BARS"
        .fill   44, 1, ' '
        .ascii  "BARS"
        .fill   44, 1, ' '
        .ascii  "GM 00000000-00"
        dc.w    0
        .ascii  "J"
        .fill   15, 1, ' '
        dc.l    0, __rom_end - 1, 0xff0000, 0xffffff
        .fill   64, 1, ' '
        .ascii  "JUE"
        .fill   13, 1, ' '

        .text
        .globl  _start
_start:
        move    #0x2700,sr
        move.b  VERSION,d0
        andi.b  #0x0f,d0
        beq.s   1f
        move.l  #0x53454741,TMSS
1:      lea     __bss_start,a0          /* the variables without values: zeros */
        lea     __bss_end,a1
        bra.s   3f
2:      clr.w   (a0)+
3:      cmpa.l  a1,a0
        blo.s   2b
        lea     __data_load,a0          /* those with values, from the ROM */
        lea     __data_start,a1
        lea     __data_end,a2
        bra.s   5f
4:      move.w  (a0)+,(a1)+
5:      cmpa.l  a2,a1
        blo.s   4b
        jsr     main
6:      bra.s   6b

vblank:
        addq.w  #1,frames
        rte

exception:
        bra.s   exception
