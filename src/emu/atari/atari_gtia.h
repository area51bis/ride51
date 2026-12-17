/*
 * emu/atari/atari_gtia.h - GTIA: the picture from ANTIC's playfield, players and missiles
 * (22 §4, D-148).
 *
 * GTIA draws a color clock at a time from what ANTIC sends on the ANx bus for it (an[x]: 0
 * the background, 4-7 PF0-PF3 on a low resolution line; on a high resolution line 4-7 the
 * pixel pair %00-%11 inside the playfield, 0 the border) and from its eight objects. A line
 * is 228 color clocks; x 34-221 are visible, lines 8-247 too (ATARI_GTIA_W x
 * ATARI_GTIA_H pixels: two a color clock, a hires pixel each; their values Atari colors,
 * hue << 4 | luma).
 *
 * The objects: a player's or missile's shift register loads (ORed) its graphics where the
 * horizontal counter meets its position, then shifts out a bit every one, two or four color
 * clocks as its two-bit state machine counts ((state + 1) AND size: size %10 locks in state
 * %10). Their colors and the playfield's go through the priority logic (PRIOR bits 0-3, the
 * fifth player, multicolor players: the hardware's equations as a table of the 4096 layer
 * combinations) to the color registers ORed; collisions latch between objects and the
 * playfield (PF2 for hires 1 bits) in the visible area. The hires lines' 1 bits take PF1's
 * luma over whatever wins. PRIOR bits 6-7: the GTIA modes (16 lumas, 9 colors from the
 * registers one color clock late, 16 hues), a pixel from two color clocks' low bits.
 *
 * Time: a write reaches the picture some color clocks after its cycle's first (2 * cycle: a
 * color register 1 after, PRIOR 2, the graphics 3, positions and sizes 5; 22 §4);
 * atari_gtia_write queues it at that color clock and atari_gtia_draw applies it when it gets
 * there. Color clocks are counted from the frame's start (line * 228 + x).
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_ATARI_ATARI_GTIA_H
#define EMU_ATARI_ATARI_GTIA_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define ATARI_GTIA_CLOCKS  228u   /* color clocks a line */
#define ATARI_GTIA_LEFT    34u    /* the first visible color clock ($22) */
#define ATARI_GTIA_RIGHT   222u   /* past the last ($DD) */
#define ATARI_GTIA_TOP     8u     /* the first visible line */
#define ATARI_GTIA_BOTTOM  248u   /* past the last */
#define ATARI_GTIA_W       ((ATARI_GTIA_RIGHT - ATARI_GTIA_LEFT) * 2u)   /* 376 */
#define ATARI_GTIA_H       (ATARI_GTIA_BOTTOM - ATARI_GTIA_TOP)          /* 240 */
#define ATARI_GTIA_QUEUE   32u

/* The write registers. */
#define ATARI_HPOSP0 0x00u
#define ATARI_HPOSM0 0x04u
#define ATARI_SIZEP0 0x08u
#define ATARI_SIZEM  0x0Cu
#define ATARI_GRAFP0 0x0Du
#define ATARI_GRAFM  0x11u
#define ATARI_COLPM0 0x12u
#define ATARI_COLPF0 0x16u
#define ATARI_COLBK  0x1Au
#define ATARI_PRIOR  0x1Bu
#define ATARI_VDELAY 0x1Cu
#define ATARI_GRACTL 0x1Du
#define ATARI_HITCLR 0x1Eu
#define ATARI_CONSOL 0x1Fu

/* A write waiting for its color clock. */
typedef struct AtariGtiaWrite {
    uint32_t at;          /* the color clock it takes effect at */
    uint8_t  reg, value;
} AtariGtiaWrite;

typedef struct AtariGtia {
    bool     pal;
    /* The registers. */
    uint8_t  hpos[8];          /* players 0-3, missiles 0-3 */
    uint8_t  size[8];          /* their sizes, 0-3 */
    uint8_t  graf[8];          /* players' 8 bits; missiles' 2 bits each in graf[4..7] */
    uint8_t  color[9];         /* COLPM0-3, COLPF0-3, COLBK */
    uint8_t  prior, vdelay, gractl;
    uint8_t  consol_out;       /* bits 0-3 pulled low by the CPU (bit 3 the speaker) */
    uint8_t  consol_in;        /* the console keys' lines (low: pressed), bits 0-2 */
    uint8_t  trig[4];          /* the trigger lines (1: inactive) */
    uint8_t  trig_latched[4];  /* with GRACTL bit 2: latched low */
    /* The collisions: M0PF-M3PF, P0PF-P3PF, M0PL-M3PL, P0PL-P3PL. */
    uint8_t  coll[16];
    /* The objects' shift registers and states. */
    uint8_t  shift[8], state[8];
    uint8_t  trigger_at[256];  /* the objects whose position is each color clock (bits) */
    /* The priority logic for PRIOR's bits 0-5: each layer combination's color registers. */
    uint16_t pri[4096];
    uint8_t  pri_for;          /* PRIOR's bits 0-5 it was made for (or FFh) */
    uint8_t  or_color[512];    /* each set of color registers ORed */
    bool     or_dirty;
    /* Drawing. */
    uint32_t drawn;            /* the color clocks drawn this frame */
    const uint8_t *an;         /* ANTIC's codes for the current line (ATARI_GTIA_CLOCKS + 16) */
    bool     hires;            /* the current line's: ANTIC's hires mode */
    bool     hires_off;        /* a GTIA mode turned hires off for the rest of the line */
    bool     unblanked;        /* a vertical blank's line left unblanked: its objects collide */
    /* The picture: drawn into `frame`, the last complete one `picture` (they swap). */
    uint8_t  buffers[2][ATARI_GTIA_W * ATARI_GTIA_H];
    uint8_t *frame, *picture;
    AtariGtiaWrite queue[ATARI_GTIA_QUEUE];
    unsigned queued;
} AtariGtia;

/* Power on: the registers cleared, the picture black. */
void atari_gtia_init(AtariGtia *gtia, bool pal);

/* Draws up to color clock `to` of the frame (not included), applying the writes queued before
 * each color clock it draws. */
void atari_gtia_draw(AtariGtia *gtia, uint32_t to);

/* A new line: `an` ANTIC's codes for it (`hires`: its mode's, which ANTIC may set later in
 * `hires`). A new frame: the color clocks count from 0 again. */
void atari_gtia_line(AtariGtia *gtia, const uint8_t *an, bool hires);
void atari_gtia_frame(AtariGtia *gtia);

/* The visible lines all drawn: `frame` becomes the picture. */
void atari_gtia_complete(AtariGtia *gtia);

/* Register `reg` (0-1Fh) written at the color clock `at` its effect needs (the caller's
 * delay); a register without a delay (VDELAY, GRACTL, HITCLR, CONSOL) applies at once, the
 * picture drawn up to `at` first. */
void atari_gtia_write(AtariGtia *gtia, uint8_t reg, uint8_t value, uint32_t at);

/* Register `reg` (0-1Fh) read (collisions, triggers, PAL, CONSOL; FFh-free: GTIA drives the
 * bus). */
uint8_t atari_gtia_read(const AtariGtia *gtia, uint8_t reg);

/* ANTIC's player and missile DMA for line `line`: the graphics GRACTL lets in (VDELAY: odd
 * lines only). */
void atari_gtia_dma_missiles(AtariGtia *gtia, uint8_t data, unsigned line);
void atari_gtia_dma_player(AtariGtia *gtia, unsigned player, uint8_t data, unsigned line);

/* A trigger's line (`down`: pressed), the console keys (bits 0-2 low: Start, Select, Option). */
void atari_gtia_set_trigger(AtariGtia *gtia, unsigned trigger, bool down);
void atari_gtia_set_console(AtariGtia *gtia, uint8_t keys);

CORE_EXTERN_C_END

#endif /* EMU_ATARI_ATARI_GTIA_H */
