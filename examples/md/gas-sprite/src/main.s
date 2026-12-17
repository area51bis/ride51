/*
 * main.s - A sprite moved by the first pad over a checkered plane that scrolls (RIDE51's
 * Mega Drive example, GNU as).
 *
 * The VRAM cleared, two tiles and two palettes written through the VDP's data port, plane
 * B filled with the checkered tile; once a frame (the vertical interrupt): the pad read,
 * the sprite moved by its directions (A faster) and kept on the screen, its entry in the
 * sprite table written, plane B scrolled a pixel to the left.
 */
#define VDP_DATA     0xc00000
#define VDP_CONTROL  0xc00004
#define VERSION      0xa10001
#define PAD1_DATA    0xa10003
#define PAD1_CONTROL 0xa10009
#define TMSS         0xa14000

/* The VDP's command to write VRAM, CRAM or VSRAM from `addr` */
#define VRAM_WRITE(addr) (0x40000000 | (((addr) & 0x3fff) << 16) | ((addr) >> 14))
#define CRAM_WRITE(addr) (0xc0000000 | ((addr) << 16))

#define PLANE_B   0xe000                /* the VDP's tables in VRAM (its registers below) */
#define SPRITES   0xf800
#define HSCROLL   0xfc00

#define TILE_CHECK 1
#define TILE_BALL  2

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
        .ascii  "SPRITE"
        .fill   42, 1, ' '
        .ascii  "SPRITE"
        .fill   42, 1, ' '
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
1:      lea     0xff0000,a0             /* the work RAM cleared */
        move.w  #0x3fff,d1
2:      clr.l   (a0)+
        dbra    d1,2b
        lea     VDP_CONTROL,a0
        lea     VDP_DATA,a1
        lea     vdp_registers(pc),a2
        moveq   #VDP_REGISTER_COUNT - 1,d1
3:      move.w  (a2)+,(a0)
        dbra    d1,3b
        bsr     clear_vram
        bsr     load_graphics
        move.w  #128 + 160 - 4,x        /* the sprite in the middle */
        move.w  #128 + 112 - 4,y
        move.b  #0x40,PAD1_CONTROL
        move    #0x2500,sr

main:
        bsr     wait_frame
        bsr     read_pad                /* d0: the buttons held */
        moveq   #1,d2                   /* the speed: 1, or 3 with A */
        btst    #6,d0
        beq.s   1f
        moveq   #3,d2
1:      move.w  x,d3
        move.w  y,d4
        btst    #2,d0                   /* left */
        beq.s   2f
        sub.w   d2,d3
2:      btst    #3,d0                   /* right */
        beq.s   3f
        add.w   d2,d3
3:      btst    #0,d0                   /* up */
        beq.s   4f
        sub.w   d2,d4
4:      btst    #1,d0                   /* down */
        beq.s   5f
        add.w   d2,d4
5:      move.w  #128,d5                 /* kept on the 320 x 224 screen */
        move.w  #128 + 320 - 8,d6
        bsr     clamp
        move.w  d3,x
        move.w  d4,d3
        move.w  #128 + 224 - 8,d6
        bsr     clamp
        move.w  d3,y
        move.l  #VRAM_WRITE(SPRITES),(a0)     /* sprite 0: Y, size and link, tile, X */
        move.w  y,(a1)
        move.w  #0x0000,(a1)
        move.w  #0x2000 | TILE_BALL,(a1)      /* palette 1 */
        move.w  x,(a1)
        subq.w  #1,scroll
        move.l  #VRAM_WRITE(HSCROLL + 2),(a0) /* plane B's horizontal scroll */
        move.w  scroll,(a1)
        bra     main

/* d3 kept between d5 and d6. */
clamp:
        cmp.w   d5,d3
        bge.s   1f
        move.w  d5,d3
1:      cmp.w   d6,d3
        ble.s   2f
        move.w  d6,d3
2:      rts

/* The 64 KB of VRAM set to 0 (tile 0 empty, the tables cleared). */
clear_vram:
        move.l  #VRAM_WRITE(0),(a0)
        move.w  #0x7fff,d1
1:      move.w  #0,(a1)
        dbra    d1,1b
        rts

/* The tiles from tile 1, the palettes 0 and 1, plane B filled with the checkered tile. */
load_graphics:
        move.l  #VRAM_WRITE(TILE_CHECK * 32),(a0)
        lea     tiles(pc),a2
        moveq   #TILE_LONGS - 1,d1
1:      move.l  (a2)+,(a1)
        dbra    d1,1b
        move.l  #CRAM_WRITE(0),(a0)
        lea     palettes(pc),a2
        moveq   #PALETTE_WORDS - 1,d1
2:      move.w  (a2)+,(a1)
        dbra    d1,2b
        move.l  #VRAM_WRITE(PLANE_B),(a0)
        move.w  #64 * 32 - 1,d1
3:      move.w  #TILE_CHECK,(a1)
        dbra    d1,3b
        rts

wait_frame:
        move.w  frames,d0
1:      cmp.w   frames,d0
        beq.s   1b
        rts

/* The first pad's buttons, 1 held: 0 up, 1 down, 2 left, 3 right, 4 B, 5 C, 6 A, 7 Start. */
read_pad:
        move.b  #0x40,PAD1_DATA
        nop
        nop
        move.b  PAD1_DATA,d0
        andi.b  #0x3f,d0
        move.b  #0x00,PAD1_DATA
        nop
        nop
        move.b  PAD1_DATA,d1
        andi.b  #0x30,d1
        lsl.b   #2,d1
        or.b    d1,d0
        not.b   d0
        andi.w  #0xff,d0
        rts

vblank:
        addq.w  #1,frames
        rte

exception:
        bra.s   exception

/* Mode 5, 320 wide, display and vertical interrupt on; plane A C000h, window D000h, plane B
 * E000h, sprites F800h, scroll FC00h; the scroll by the whole screen; planes of 64 x 32. */
vdp_registers:
        dc.w    0x8004, 0x8174, 0x8230, 0x8334, 0x8407, 0x857c, 0x8700, 0x8aff
        dc.w    0x8b00, 0x8c81, 0x8d3f, 0x8f02, 0x9001, 0x9100, 0x9200
        .equ    VDP_REGISTER_COUNT, (. - vdp_registers) / 2

/* Four bits a pixel, a row a long word. */
tiles:
        dc.l    0x11112222, 0x11112222, 0x11112222, 0x11112222    /* checkered */
        dc.l    0x22221111, 0x22221111, 0x22221111, 0x22221111
        dc.l    0x00111100, 0x01111110, 0x11211111, 0x12211111    /* the ball */
        dc.l    0x11111111, 0x11111111, 0x01111110, 0x00111100
        .equ    TILE_LONGS, (. - tiles) / 4

/* 0BGR, three bits each: palette 0 (the background, the checks), palette 1 (the ball). */
palettes:
        dc.w    0x0000, 0x0400, 0x0a20, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0
        dc.w    0x0000, 0x00ee, 0x0eee
        .equ    PALETTE_WORDS, (. - palettes) / 2

        .bss
frames: .space  2
x:      .space  2                       /* the sprite's position, as the VDP takes it */
y:      .space  2
scroll: .space  2
