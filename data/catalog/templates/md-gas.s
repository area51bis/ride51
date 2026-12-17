/*
 * main.s - A Mega Drive program in 68000 assembly for GNU as (RIDE51's template).
 *
 * The 68000's vectors and the cartridge's header, the start (the TMSS unlocked, the work
 * RAM cleared, the variables with values copied from the ROM, the VDP set up), then once
 * a frame: the first pad read, and the background's color changed by its buttons (A red,
 * B green, C white; none: blue). md.ld places it: the ROM from 000000h, the RAM from
 * FF0000h.
 *
 * Assembled as SGDK assembles: the C preprocessor first (#define, #include, comments
 * like these), then GNU as with Motorola's syntax and registers without '%'.
 */
#define VDP_DATA     0xc00000
#define VDP_CONTROL  0xc00004
#define VERSION      0xa10001
#define PAD1_DATA    0xa10003
#define PAD1_CONTROL 0xa10009
#define TMSS         0xa14000

        .section .text.boot

/* ---- The vectors: the stack's top, the start, the exceptions and interrupts ---------- */
vectors:
        dc.l    0x01000000              /* the stack grows down from the RAM's end */
        dc.l    _start
        .rept   28                      /* 2-29: errors, traps, interrupts 1-5 */
        dc.l    exception
        .endr
        dc.l    vblank                  /* 30: level 6, the VDP's vertical interrupt */
        dc.l    exception               /* 31: level 7 */
        .rept   32                      /* 32-63: TRAP #0-15, reserved */
        dc.l    exception
        .endr

/* ---- The header (100h-1FFh) ---------------------------------------------------------- */
header:
        .ascii  "SEGA MEGA DRIVE "      /* the console */
        .ascii  "(C)RIDE 2026.DEC"      /* the maker and the date */
        .ascii  "HELLO"                 /* the name in Japan ... */
        .fill   43, 1, ' '
        .ascii  "HELLO"                 /* ... and elsewhere */
        .fill   43, 1, ' '
        .ascii  "GM 00000000-00"        /* kind, serial, version */
        dc.w    0                       /* the checksum (not checked) */
        .ascii  "J"                     /* a three-button pad */
        .fill   15, 1, ' '
        dc.l    0, __rom_end - 1        /* the ROM */
        dc.l    0xff0000, 0xffffff      /* the RAM */
        .fill   12, 1, ' '              /* no SRAM */
        .fill   52, 1, ' '              /* modem, notes */
        .ascii  "JUE"                   /* the regions */
        .fill   13, 1, ' '

/* ---- The start ------------------------------------------------------------------------- */
        .text
        .globl  _start
_start:
        move    #0x2700,sr              /* no interrupts while it starts */
        move.b  VERSION,d0              /* a console with the TMSS (version 1 and up) ... */
        andi.b  #0x0f,d0
        beq.s   1f
        move.l  #0x53454741,TMSS        /* ... lets the VDP work once it reads "SEGA" */
1:      lea     0xff0000,a0             /* the work RAM cleared */
        move.w  #0x3fff,d1
2:      clr.l   (a0)+
        dbra    d1,2b
        lea     __data_load,a0          /* the variables with values, from the ROM */
        lea     __data_start,a1
        lea     __data_end,a2
        bra.s   4f
3:      move.w  (a0)+,(a1)+
4:      cmpa.l  a2,a1
        blo.s   3b
        lea     VDP_CONTROL,a0          /* the VDP's registers */
        lea     vdp_registers(pc),a1
        moveq   #VDP_REGISTER_COUNT - 1,d1
5:      move.w  (a1)+,(a0)
        dbra    d1,5b
        move.b  #0x40,PAD1_CONTROL      /* the pad's TH an output */
        move    #0x2500,sr              /* the vertical interrupt let in */

/* ---- Once a frame ------------------------------------------------------------------------- */
main:
        bsr.s   wait_frame
        bsr.s   read_pad                /* d0: the buttons held */
        move.w  #0x0e00,d1              /* blue */
        btst    #6,d0                   /* A */
        beq.s   1f
        move.w  #0x000e,d1              /* red */
1:      btst    #4,d0                   /* B */
        beq.s   2f
        move.w  #0x00e0,d1              /* green */
2:      btst    #5,d0                   /* C */
        beq.s   3f
        move.w  #0x0eee,d1              /* white */
3:      move.l  #0xc0000000,VDP_CONTROL /* CRAM's color 0, the background's */
        move.w  d1,VDP_DATA
        bra.s   main

/* Waits for the next vertical interrupt. */
wait_frame:
        move.w  frames,d0
1:      cmp.w   frames,d0
        beq.s   1b
        rts

/* The first pad's buttons, a bit each, 1 held: 0 up, 1 down, 2 left, 3 right, 4 B, 5 C,
 * 6 A, 7 Start. */
read_pad:
        move.b  #0x40,PAD1_DATA         /* TH high: C, B, right, left, down, up */
        nop
        nop
        move.b  PAD1_DATA,d0
        andi.b  #0x3f,d0
        move.b  #0x00,PAD1_DATA         /* TH low: Start, A */
        nop
        nop
        move.b  PAD1_DATA,d1
        andi.b  #0x30,d1
        lsl.b   #2,d1
        or.b    d1,d0
        not.b   d0                      /* the pad reads 0 for a button held */
        andi.w  #0xff,d0
        rts

/* The vertical interrupt: a frame more. */
vblank:
        addq.w  #1,frames
        rte

/* Any other exception: stays there, for the debugger to see. */
exception:
        bra.s   exception

/* The VDP's registers: mode 5, 320 pixels wide, the display, the vertical interrupt; the
 * planes' tables in VRAM; the background color CRAM's 0. */
vdp_registers:
        dc.w    0x8004, 0x8174, 0x8230, 0x8334, 0x8407, 0x857c, 0x8700, 0x8aff
        dc.w    0x8b00, 0x8c81, 0x8d3f, 0x8f02, 0x9001, 0x9100, 0x9200
        .equ    VDP_REGISTER_COUNT, (. - vdp_registers) / 2

        .bss
frames: .space  2                       /* vertical interrupts since the start */
