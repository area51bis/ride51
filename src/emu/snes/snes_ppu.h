/*
 * emu/snes/snes_ppu.h - The SNES's two PPUs (20 §4, D-138).
 *
 * Their registers on the B bus (2100h-213Fh), VRAM's 64 KB, CGRAM's 256
 * colors and OAM's 544 bytes, and the picture: backgrounds in modes 0-7
 * (offset-per-tile, hi-res, Mode 7 with EXTBG, mosaic), 128 sprites (32 a
 * line, 34 slivers), the two windows, color math, brightness, forced
 * blank, overscan, interlace and pseudo hi-res.
 *
 * By the dot, lazily: the picture is drawn up to the dot a register write
 * lands on before it takes effect, so a line's pixels drawn after a write
 * use the new value; a line without writes is drawn at once. Pixel x of a
 * line is drawn at H 56 + 4x (master cycles into the line), so the
 * line's pixels are done before hblank's HDMA (H 1104) changes the next.
 * Picture rows are the lines 1 to the picture's last (224, or 239 with
 * overscan); sprites are compared with the line before (the chip
 * evaluates them a line ahead), so a sprite at Y appears a line under
 * the background's row Y with no scroll, as on the console.
 *
 * VRAM is written only in vblank or forced blank (writes in the picture
 * dropped, as the chip). OAM and CGRAM are read and written in the picture
 * where the chip is reading them (ares's): OAM at the sprite it last found in
 * range or is fetching, CGRAM (H 88 to 1096 of lines 1 on) at the color it
 * last read for a pixel.
 *
 * The picture: SNES_PICTURE_WIDTH (512) pixels a row, each 15-bit BGR
 * after brightness; hi-res and pseudo hi-res give each half its own, other
 * modes the same pixel twice. A line is 2 rows: an interlaced picture's
 * field draws its own, others only the first.
 */
#ifndef EMU_SNES_SNES_PPU_H
#define EMU_SNES_SNES_PPU_H

#include "core/defs.h"
#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define SNES_PICTURE_WIDTH 512u
#define SNES_PICTURE_LINES 239u      /* the picture's lines with overscan */
#define SNES_VRAM_SIZE     0x10000u
#define SNES_OAM_SIZE      544u

struct SnesMachine;

/* A screen's pixels for the line being drawn: the color (15-bit BGR), the priority (0:
 * transparent), the layer (SNES_LAYER_*; a sprite of palettes 0-3 SNES_LAYER_OBJ_LOW) and
 * the CGRAM index the color was read from (SNES_DIRECT_COLOR: none, BG1's direct color). */
enum { SNES_LAYER_BG1, SNES_LAYER_BG2, SNES_LAYER_BG3, SNES_LAYER_BG4, SNES_LAYER_OBJ,
       SNES_LAYER_BACK, SNES_LAYER_OBJ_LOW };

#define SNES_DIRECT_COLOR 0x100u

typedef struct SnesScreenLine {
    uint16_t color[256];
    uint16_t index[256];
    uint8_t  priority[256];
    uint8_t  layer[256];
} SnesScreenLine;

/* A pixel's color math, kept for the next pixel's left half in hi-res: enabled, the main
 * screen not forced black, the sub screen's pixel (not the fixed color) taken, halved, and
 * the main screen's color. */
typedef struct SnesMath {
    bool     enable, clear, screen, halve;
    uint16_t color;
} SnesMath;

typedef struct SnesPpu {
    /* Memory. */
    uint8_t  vram[SNES_VRAM_SIZE];
    uint16_t cgram[256];
    uint8_t  oam[SNES_OAM_SIZE];
    /* 2100h-2133h. */
    uint8_t  inidisp, obsel, bgmode, mosaic, vmain, m7sel;
    uint8_t  bgsc[4], bgnba[2];
    uint16_t hofs[4], vofs[4];
    uint8_t  bg_latch, m7_latch;      /* the scroll registers' and Mode 7's previous byte */
    uint8_t  hofs_latch;              /* PPU2's: the H scroll registers' previous byte */
    int16_t  m7[4];                   /* A, B, C, D (8.8) */
    int16_t  m7x, m7y, m7hofs, m7vofs; /* 13 bits, signed */
    uint16_t vram_address;            /* words */
    uint16_t vram_latch;              /* the word read ahead */
    uint16_t oam_base;                /* OAMADD (words) */
    uint16_t oam_address;             /* bytes, 10 bits */
    uint8_t  oam_latch;
    uint8_t  oam_reading;             /* the sprite the chip read last in the last picture */
    bool     oam_priority;            /* the first sprite rotated (OAMADDH bit 7) */
    uint8_t  cg_address;
    bool     cg_high;                 /* the next CGDATA byte the high one */
    uint8_t  cg_latch;
    uint8_t  wsel[3];                 /* W12SEL, W34SEL, WOBJSEL */
    uint8_t  wh[4];
    uint8_t  wlog[2];
    uint8_t  tm, ts, tmw, tsw;
    uint8_t  cgwsel, cgadsub;
    uint16_t fixed;                   /* COLDATA: 15-bit BGR */
    uint8_t  setini;
    /* Reads: the multiplier's product, the latched counters, the open buses. */
    uint16_t hcounter, vcounter;
    bool     hcounter_high, vcounter_high, counters_latched;
    uint8_t  ppu1_mdr, ppu2_mdr;
    bool     range_over, time_over;
    /* The drawing: the line next drawn and its next pixel (from line 1), and the vertical
     * mosaic's block. */
    unsigned line, x;
    unsigned h;                       /* the H of the last time drawn to (in the picture) */
    EmuTime  line_time;               /* when that line began */
    EmuTime  due;                     /* before this, nothing more to draw (0: unknown) */
    unsigned mosaic_line, mosaic_left;
    bool     picture_interlace;       /* the last picture's */
    unsigned picture_lines;
    uint64_t pictures;
    EmuTime  picture_at;
    /* The line's sprites: their OAM indexes in range, and the line's pixels (drawn once a
     * line, from the line before's evaluation). */
    uint8_t  obj_color[256];          /* 0: transparent; else the CGRAM index */
    uint8_t  obj_priority[256];
    unsigned obj_line;                /* the line obj_* are for (0: none) */
    uint8_t  obj_rows[256][16];       /* each line's sprites (bit i: sprite i) by their rows */
    bool     obj_dirty;               /* obj_rows to be made again */
    SnesScreenLine main, sub;
    SnesMath math;
    uint16_t picture[2u * SNES_PICTURE_LINES][SNES_PICTURE_WIDTH];
} SnesPpu;

/* Power on: memory as bsnes leaves it (VRAM, OAM and CGRAM zero), the registers. */
void snes_ppu_power_on(struct SnesMachine *machine);
/* /RESET: forced blank. */
void snes_ppu_reset(struct SnesMachine *machine);

/* The B bus's PPU registers installed in the machine's tables. */
void snes_ppu_attach(struct SnesMachine *machine);

/* Drawn up to `now`. */
void snes_ppu_catch_up(struct SnesMachine *machine, EmuTime now);

/* At the picture's end (the machine's vblank, line vdisp): the rest drawn, the picture
 * complete, OAM's address reloaded. */
void snes_ppu_vblank(struct SnesMachine *machine, EmuTime now);

/* At a frame's start: line 1 next. */
void snes_ppu_frame(struct SnesMachine *machine);

/* 4201h's bit 7 falling (or 2137h read): the H and V counters latched at `now`. */
void snes_ppu_latch_counters(struct SnesMachine *machine, EmuTime now);

/* The last complete picture as 0x00RRGGBB: SNES_PICTURE_WIDTH x snes_ppu_picture_height,
 * a line's first row twice when it is not interlaced. */
unsigned snes_ppu_picture_height(const SnesPpu *ppu);
void     snes_ppu_picture_rgb(const SnesPpu *ppu, uint32_t *pixels, int stride);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_PPU_H */
