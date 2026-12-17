/*
 * emu/tms9918/tms9918.h - The TMS9918 family of video display processors:
 * the TMS9918A / TMS9929A (16 §4, D-098: the MSX1's; the SG-1000's),
 * Sega's 315-5124 and 315-5246 (17 §4, D-099: the Master System's), which
 * extend it with mode 4, CRAM, the line interrupt and the counters, the
 * 315-5378 (17 §9, D-115: the Game Gear's, the 315-5246 with a CRAM of 12
 * bits a color, two bytes an entry: the first, even, latched, the second
 * writes both), and
 * Yamaha's V9938 (16 §12, D-100: the MSX2's). Each chip a row of data
 * (TmsChipInfo); the drawing, time and ports shared.
 *
 * The V9938 (16 §12): 128 KB of VRAM (R14 the address's bits 14-16), 47
 * registers (0-23; 32-46 the command engine's, kept), status registers
 * 0-9 by R15, the palette (port 2: R16's entry, two bytes, 9 bits a
 * color), port 3 the indirect register (R17's); its TV system and 192 or
 * 212 lines by R9 at each frame's start; the vertical scroll (R23); the
 * line interrupt (R19 - R23's line, at the right border; S1's FH);
 * text 2 (80 columns, R12-R13's blink); its CPU accesses in its own
 * slots (openMSX's tables and requests: a second request waits behind
 * the first, one before the first's slot is lost; a read takes a slot
 * just after it; delays in memory cycles, late and tight slots). Its
 * picture twice as wide (TMS_PICTURE_MAX_WIDTH): a pixel of the 256-wide
 * modes two columns.
 *
 * Time: the chip counts ticks of the master clock, 4 to a pixel, 1368 to a
 * line of 342 pixels (21.477 MHz on the MSX; the Master System's line is
 * the same 228 T-states); a machine gives its own times and how many ticks
 * each is (6 for a Z80 that runs a line in 228 T-states).
 *
 * A line, from the start of its horizontal sync (the TI data manual's
 * table 3-3, in pixels; MacDonald's the same): sync 26, blanking 2, color
 * burst 14, blanking 8, left border 13 (text 19), active 256 (text 240),
 * right border 15 (text 25), blanking 8. A frame (TmsLayout): the top
 * border, the active lines, the bottom border, then blanking and sync to
 * 262 lines (NTSC) or 313 (PAL). Frame line 0 is the first of the top
 * border. The TMS chips: 27 + 192 + 24 (NTSC), 54 + 192 + 48 (PAL); the
 * Sega chips by their mode's lines (192, 224, 240), taken at the frame's
 * start (17 §3).
 *
 * The picture: the borders and the active area, TMS_PICTURE_WIDTH pixels
 * from the left border's first, a row each line from frame line 0
 * (tms_picture_height rows: 243 NTSC, 294 PAL); each pixel a color in the
 * chip's space: the TMS chips' indices (0-15, 0 black as transparent over
 * a backdrop 0), the Sega chips' 6-bit values (--BBGGRR; their TMS modes
 * through the fixed table SMS Power gives), the 315-5378's 12-bit ones
 * (BBBBGGGGRRRR; its TMS modes the same table's, each level times 5).
 * tms_color_rgb converts.
 *
 * Lazy (as the ULA and the Gate Array): the picture is drawn up to the
 * time of each access and at the frame's end, line by line; a register, a
 * VRAM byte or a CRAM entry changed in a line takes effect from its tick.
 *
 * The CPU's VRAM accesses on the TMS chips: a data port read or write asks
 * for an access, made at the first CPU slot of the line's table at least
 * 28 ticks later (openMSX's VDPAccessSlots tables for the TMS99x8: the
 * display's by mode, or the screen-off one in the blank and the vertical
 * border); a request while one is pending replaces it, so a CPU too fast
 * loses bytes as the chip does. The Sega chips make them at once (17 §10).
 * Reading gives the read-ahead buffer; writing puts the byte in it too.
 *
 * The control port: the first byte is latched and is the address's low
 * byte at once; the second sets the address's high 6 bits and, by its bits
 * 7-6: the TMS chips: bit 7 a register (bits 2-0) written with the latch,
 * else bit 6 clear a read-ahead; the Sega chips: 0 a read-ahead, 1 VRAM
 * writes, 2 a register (bits 3-0, 0-10) written with the latch, 3 CRAM
 * writes (the data port then writes CRAM, the address's low 5 bits).
 * Reading the status or the data port, or writing the data port, resets
 * the latch.
 *
 * The status: F set at the bottom border's first line on the TMS chips,
 * at the line after it on the Sega chips (V = C1h in 192 lines), at its
 * left border (openMSX's moment); /INT while it is set and IE (R1 bit 5);
 * 5S and the fifth sprite's number (else the number of the sprite where
 * the evaluation stopped, 31 at most) while F and 5S are clear; C when
 * two sprites' pattern bits meet in the active area (transparent ones
 * too). Sega's mode 4: the ninth sprite's flag (the same bit), C where
 * two opaque pixels meet, the low bits 0. Reading it clears F, 5S and C
 * (and the line flag).
 *
 * The Sega chips' line interrupt: a counter decremented at each active
 * line's left border and the line after them, reloaded from R10 on the
 * others; its underflow reloads it and sets the line flag, /INT while it
 * is set and R0 bit 4. The V counter, by the mode's table (MacDonald), a
 * line's value from its start; the H counter latched by tms_latch_h (the
 * controllers' TH): the line's pixel from the active area's first, halved
 * (00h-93h, then E9h-FFh).
 *
 * Sprites: evaluated once a line, at its first pixel drawn. The TMS modes:
 * Y = D0h ends the list; a sprite shows on line y when ((y - Y - 1) & FFh)
 * is less than its height; the first four drawn, lower numbers in front;
 * the color's bit 7 moves it 32 pixels left; none in text mode or with the
 * display blanked. Mode 4: 64, Y = D0h ends the list in 192 lines only,
 * eight a line (17 §4).
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_TMS9918_TMS9918_H
#define EMU_TMS9918_TMS9918_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define TMS_VRAM_SIZE      0x4000u  /* the TMS and Sega chips' */
#define TMS_VRAM_MAX       0x20000u /* the V9938's */
#define TMS_TICKS_PER_LINE 1368u
#define TMS_TICKS_PER_PIXEL 4u
#define TMS_PICTURE_WIDTH  284u     /* 13 + 256 + 15 pixels */
#define TMS_ACTIVE_COLUMN  13u      /* picture columns before the active area */
#define TMS_PICTURE_MAX_WIDTH (2u * TMS_PICTURE_WIDTH)   /* the V9938's */
#define TMS_PICTURE_MAX_HEIGHT 294u /* PAL's: 54 + 192 + 48 lines */
#define TMS_SEGA_REGS      11u
#define TMS_REGS           47u      /* the V9938's: 0-23, 32-46 */
#define TMS_PALETTE_SIZE   16u      /* the V9938's */
#define TMS_CRAM_SIZE      32u
#define TMS_SPRITES_MAX    8u       /* a line's, mode 4's */
#define TMS_ACCESS_DELAY   28u      /* ticks from a CPU's request to its first slot */

/* Status bits. */
#define TMS_STATUS_F      0x80u
#define TMS_STATUS_5S     0x40u
#define TMS_STATUS_C      0x20u
#define TMS_STATUS_NUMBER 0x1Fu

/* Register 1's bits. */
#define TMS_R1_16K   0x80u
#define TMS_R1_BLANK 0x40u    /* set: the display shown */
#define TMS_R1_IE    0x20u
#define TMS_R1_M1    0x10u
#define TMS_R1_M2    0x08u
#define TMS_R1_SIZE  0x02u
#define TMS_R1_MAG   0x01u
#define TMS_R0_M3    0x02u

/* The Sega chips' (17 §4). */
#define TMS_R0_HOLD_V   0x80u     /* the right 8 columns not scrolled vertically */
#define TMS_R0_HOLD_H   0x40u     /* the top 2 rows not scrolled horizontally */
#define TMS_R0_MASK_COL 0x20u     /* the left column in the backdrop */
#define TMS_R0_IE1      0x10u     /* the line interrupt */
#define TMS_R0_SHIFT    0x08u     /* sprites 8 pixels left */
#define TMS_R0_M4       0x04u
#define TMS_R1_224      0x10u     /* with M4 and R0's M3: 224 lines (the 315-5246) */
#define TMS_R1_240      0x08u     /* 240 lines */

/* The V9938's (16 §12). */
#define TMS_R0_M5       0x08u
#define TMS_R8_TP       0x20u     /* color 0 a color, not the backdrop */
#define TMS_R8_SPD      0x02u     /* sprites off */
#define TMS_R9_212      0x80u
#define TMS_R9_PAL      0x02u
#define TMS_R9_EO       0x04u     /* the even field shows the even page */
#define TMS_R9_IL       0x08u     /* interlace: the odd field's lines between the even's */
#define TMS_R45_MXC     0x40u     /* the CPU's accesses to the expansion VRAM (none here) */

/* The chips, each in its TV system. */
typedef enum TmsChip {
    TMS_9918A,                /* 60 Hz, 262 lines */
    TMS_9929A,                /* 50 Hz, 313 lines */
    TMS_5124,                 /* the Master System's (SMS1), NTSC */
    TMS_5124_PAL,
    TMS_5246,                 /* the SMS2's, NTSC */
    TMS_5246_PAL,
    TMS_5378,                 /* the Game Gear's, NTSC */
    TMS_5378_SMS,             /* the same in its Master System mode (a 315-5246, the LCD's
                               * colors) */
    TMS_V9938,                /* its TV system by R9 */
    TMS_CHIP_COUNT
} TmsChip;

/* A chip, as data. */
typedef struct TmsChipInfo {
    const char *name;
    uint16_t    lines;        /* a frame's: 262 or 313 */
    uint8_t     pal;          /* 1: PAL's borders */
    bool        sega;         /* mode 4, CRAM, codes, line interrupt, counters, no slots */
    bool        masks;        /* the 315-5124's: R2's and R5's masks, four sprites zoomed */
    bool        tall;         /* 224 and 240 lines */
    bool        v99;          /* the V9938: 128 KB, 47 registers, the palette, its modes */
    bool        gg;           /* the 315-5378: CRAM 12 bits a color, two bytes an entry */
    bool        lcd;          /* the 315-5378 in Master System mode: CRAM's 6 bits shown on
                               * the LCD, each 2-bit level times 4 of 15 (MAME's) */
} TmsChipInfo;

extern const TmsChipInfo tms_chips[TMS_CHIP_COUNT];

/* A frame's lines. */
typedef struct TmsLayout {
    uint16_t top;             /* the top border's */
    uint16_t active;
    uint16_t bottom;
    uint16_t lines;           /* all of them: 262 or 313 */
} TmsLayout;

/* A CPU's VRAM access asked for, waiting for its slot. */
typedef struct TmsAccess {
    uint64_t at;                  /* its slot (ticks) */
    uint64_t dummy;               /* the V9938's: the slot before it spent on a dummy read
                                   * (UINT64_MAX: none) */
    uint8_t  value;               /* what it writes */
    bool     write;
} TmsAccess;

/* Mode 4 (the Sega chips'; the Mega Drive's VDP too) as its lines are made from: the chip's
 * memory and registers, and what a line found. */
typedef struct TmsMode4 {
    const uint8_t *vram;          /* 16 KB by mode 4's addresses */
    const uint8_t *reg;           /* registers 0-10 */
    bool     masks;               /* the 315-5124's: R2's and R5's masks, four sprites zoomed */
    bool     tall;                /* 224 or 240 lines: the name table's rows do not wrap */
    uint8_t  vscroll;             /* R9, taken at the active area's start */
    uint8_t  hscroll;             /* R8, taken at each line's start */
    uint8_t  sprite_count;
    uint8_t  sprites[TMS_SPRITES_MAX];   /* the line's sprites, front first */
    uint8_t  line_rows;           /* the pattern rows the line reads (a bit each) */
    uint16_t line_names[2];       /* its name table rows (scrolled, held) */
} TmsMode4;

/* Active line `y` into `p` (its 256 pixels: CRAM indices 0-31, bit 7 set where the
 * background is in front of sprites: TMS_MODE4_INDEX masks it off), `hit` marking the columns
 * where two sprites' opaque pixels meet; the sprites evaluated unless `evaluated`. Records the
 * pattern rows and name rows the line reads. Whether a ninth sprite was met. */
bool tms_mode4_line(TmsMode4 *m, unsigned y, bool evaluated, uint8_t *p, uint8_t *hit);

/* The sprites on active line `y` evaluated, as the chip does as the line starts: whether a
 * ninth was met (the status's flag). */
bool tms_mode4_evaluate(TmsMode4 *m, unsigned y);

/* A border line's sprites (its V counter `v`, the display on): not shown, their collisions
 * marked in `hit` (the 315-5124's, FluBBa's VDP test); no overflow. */
void tms_mode4_border(TmsMode4 *m, unsigned v, uint8_t *hit);

/* Whether VRAM byte `address` is one the line made last reads. */
bool tms_mode4_reads(const TmsMode4 *m, unsigned address);

struct TmsSlots;                  /* a line's access slots (tms9918.c) */

typedef struct Tms9918 {
    const TmsChipInfo *chip;
    TmsLayout layout;             /* the frame under way's */
    uint32_t ticks_per_unit;      /* master ticks per machine time unit */
    uint8_t  vram[TMS_VRAM_MAX];  /* by the addresses of the mode R1's bit 7 chooses */
    uint32_t vram_mask;           /* the chip's VRAM's size - 1 */
    bool     vram_4k;             /* `vram` in 4K mode's order (R1 bit 7 clear) */
    uint8_t  reg[TMS_REGS];       /* the TMS chips': 0-7; the Sega chips': 0-10 */
    uint16_t cram[TMS_CRAM_SIZE]; /* the Sega chips' colors (6 bits); the V9938's palette
                                   * (its first 16: 9 bits, GGGRRRBBB) */
    uint8_t  status;              /* the V9938's S0 */
    uint16_t collision_x;         /* the V9938: the collision's place (S3-S6) */
    uint16_t collision_y;
    uint16_t address;             /* the CPU's, 14 bits (the V9938's R14 above them) */
    uint8_t  code;                /* the Sega chips': the control word's bits 7-6 */
    uint8_t  latch;               /* the control port's first byte (the V9938's palette's) */
    uint8_t  cram_latch;          /* the 315-5378: an entry's first CRAM byte */
    bool     latched;             /* the next control byte is the second */
    bool     palette_latched;     /* the V9938: the next palette byte is the second */
    bool     blink;               /* the V9938: text 2's blink colors shown */
    uint8_t  blink_count;         /* frames until the blink changes, 0: never */
    bool     odd;                 /* the V9938: S2's E/O, the frame's field */
    bool     interlaced;          /* the V9938: R9's IL at the frame's start: the odd field
                                   * drawn into odd_field */
    int8_t   v_adjust;            /* the V9938: R18's lines down (< 0 up), the frame's */
    uint8_t  buffer;              /* the read-ahead buffer */
    bool     frame_irq;           /* the frame interrupt (F's, the Sega chips' a little apart) */
    /* the Sega chips' interrupt and counters */
    bool     line_flag;
    uint8_t  line_counter;
    TmsMode4 m4;                  /* mode 4's view of the chip, its scrolls */
    uint8_t  h_latched;           /* the H counter as tms_latch_h took it */
    /* from the registers, kept as they change */
    uint8_t  mode;                /* M1-M5 as an index */
    bool     planar;              /* the V9938's graphics 6 and 7: VRAM's banks interleaved */
    const struct TmsSlots *slot_table[2];   /* a line's slots: the screen off's, the display's */
    uint8_t  bitmap;              /* the V9938's graphics 4-7: 1-4, else 0 */
    /* the V9938's command engine (R32-R46, S2, S7-S9) */
    uint32_t cmd_sx, cmd_sy, cmd_dx, cmd_dy, cmd_nx, cmd_ny;
    uint32_t cmd_asx, cmd_adx, cmd_anx;   /* where it is (ASX: S8-S9) */
    uint32_t cmd_width, cmd_lines;        /* a block's pixels (bytes) a line, lines left */
    uint8_t  cmd_color, cmd_arg, cmd;     /* R44-R46; cmd 0: none */
    uint8_t  cmd_status;                  /* S2's TR, BD, CE */
    uint8_t  cmd_phase;                   /* which access of a pixel's */
    uint8_t  cmd_src, cmd_dst;            /* the bytes it read */
    bool     cmd_transfer;                /* the CPU gave (took) its byte */
    uint64_t cmd_at;                      /* its next access (ticks); none: TMS_CMD_WAITING */
    /* the accesses the CPU asked for, waiting for their slots: one (the V9938's a second
     * behind it) */
    TmsAccess access[2];
    uint8_t   accesses;
    uint64_t  last_slot;          /* the V9938's: the slot its last request was given ... */
    bool      last_late;          /* ... and whether it is a late one */
    /* time, in master ticks */
    uint64_t frame_start;         /* frame line 0's first tick */
    uint64_t drawn;               /* the picture is drawn up to here */
    uint64_t frames;              /* frames completed */
    bool     frame_done;          /* a frame completed since tms_take_frame */
    /* the line being drawn */
    int      line_built;          /* the frame line in `line`, -1: none */
    int      sprites_line;        /* the frame line sprites were evaluated for, -1: none */
    uint8_t  sprite_count;
    uint8_t  sprites[TMS_SPRITES_MAX];    /* the line's sprites, front first */
    bool     line_mode4;          /* `line` holds CRAM indices (else the TMS's colors) */
    bool     line_wide;           /* `line` a column a half pixel (the V9938's 512-wide modes) */
    bool     line_g7;             /* `line` holds graphics 7's colors (GGGRRRBB) */
    uint8_t  line[TMS_PICTURE_MAX_WIDTH];
    uint8_t  line_hit[TMS_PICTURE_WIDTH];  /* its columns where two sprites meet */
    bool     line_hits;           /* any */
    uint16_t picture[TMS_PICTURE_MAX_HEIGHT][TMS_PICTURE_MAX_WIDTH];
    uint16_t odd_field[TMS_PICTURE_MAX_HEIGHT][TMS_PICTURE_MAX_WIDTH];   /* interlaced */
} Tms9918;

/* A chip whose machine counts `ticks_per_unit` master ticks a unit. */
void tms_init(Tms9918 *tms, TmsChip chip, uint32_t ticks_per_unit);

/* Another chip of the same frame (the 315-5378 and its Master System mode), as the machine
 * powers on. */
void tms_set_chip(Tms9918 *tms, TmsChip chip);

/* Power on or reset at `now`: registers 0 (display blanked, no
 * interrupt), the frame starting; VRAM kept. */
void tms_reset(Tms9918 *tms, EmuTime now);

/* Brings the chip up to `now`: the picture drawn, F set, an access due made. */
void tms_sync(Tms9918 *tms, EmuTime now);

/* The ports: `mode` 0 the data port (98h on the MSX), 1 the control and
 * status port (99h); the V9938's 2 the palette (9Ah), 3 the indirect
 * register (9Bh). A port the chip lacks: writes nothing, reads FFh. */
void    tms_write(Tms9918 *tms, unsigned mode, uint8_t value, EmuTime now);
uint8_t tms_read(Tms9918 *tms, unsigned mode, EmuTime now);

/* A debugger's writes at `now`: register `index` (its bits that exist) or a
 * VRAM byte, the CPU's address, latch and buffer untouched; the picture
 * takes them from that moment. */
void tms_set_register(Tms9918 *tms, unsigned index, uint8_t value, EmuTime now);
void tms_poke_vram(Tms9918 *tms, uint32_t address, uint8_t value, EmuTime now);

/* The chip's registers (8, 11 or 47) and VRAM (16 or 128 KB). */
unsigned tms_register_count(const Tms9918 *tms);

CORE_INLINE uint32_t tms_vram_size(const Tms9918 *tms)
{
    return tms->vram_mask + 1u;
}

/* The VRAM address of entry `index` of the name table, by the mode's
 * masks (text 2's: R2's low bits ANDed with the index's). */
uint32_t tms_name_address(const Tms9918 *tms, unsigned index);

/* Whether the V9938 shows text 2 (80 columns). */
bool tms_text2(const Tms9918 *tms);

/* A CRAM entry, as a debugger writes it (the Sega chips; the V9938's palette, GGGRRRBBB). */
void tms_poke_cram(Tms9918 *tms, unsigned index, uint16_t value, EmuTime now);

/* The Sega chips' CRAM as the CPU writes it: 32 bytes, the 315-5378's 64 (an entry's low
 * byte, then its high); a byte read, and written as a debugger writes. */
CORE_INLINE unsigned tms_cram_bytes(const Tms9918 *tms)
{
    return tms->chip->gg ? 2u * TMS_CRAM_SIZE : TMS_CRAM_SIZE;
}

uint8_t tms_cram_byte(const Tms9918 *tms, unsigned offset);
void    tms_poke_cram_byte(Tms9918 *tms, unsigned offset, uint8_t value, EmuTime now);

/* The Sega chips' counters at `now`: the V counter read; the H counter
 * latched (TH changed on a controller port) and read. */
uint8_t tms_v_counter(Tms9918 *tms, EmuTime now);
void    tms_latch_h(Tms9918 *tms, EmuTime now);

/* For a light gun: the beam at `now` (the chip brought up to it), as the picture's line and
 * column (TMS_PICTURE_WIDTH and beyond in the blanking, negative before the left border);
 * the H counter latched as at column `column` of a line (the beam passing a lit spot). */
void tms_beam(Tms9918 *tms, EmuTime now, unsigned *line, int *column);
void tms_latch_h_at(Tms9918 *tms, int column);

CORE_INLINE uint8_t tms_h_counter(const Tms9918 *tms)
{
    return tms->h_latched;
}

/* /INT, as of the last sync. */
CORE_INLINE bool tms_irq(const Tms9918 *tms)
{
    return (tms->frame_irq && (tms->reg[1] & TMS_R1_IE)) ||
           (tms->line_flag && (tms->reg[0] & TMS_R0_IE1));
}

/* When /INT may next be set: F, or the next line's interrupt (machine
 * time, rounded up). */
EmuTime tms_next_irq(const Tms9918 *tms);

/* When the frame under way ends (machine time, rounded up). */
EmuTime tms_frame_end(const Tms9918 *tms);

/* Whether a frame completed since the last call (its picture whole). */
bool tms_take_frame(Tms9918 *tms);

/* The picture's width: TMS_PICTURE_WIDTH, the V9938's twice that. */
CORE_INLINE unsigned tms_picture_width(const Tms9918 *tms)
{
    return tms->chip->v99 ? TMS_PICTURE_MAX_WIDTH : TMS_PICTURE_WIDTH;
}

/* The picture's height (the borders and active lines: the same in every mode). */
CORE_INLINE unsigned tms_picture_height(const Tms9918 *tms)
{
    return tms->layout.top + tms->layout.active + tms->layout.bottom;
}

/* The rows tms_picture_rgb gives: the picture's height, twice it interlaced (the V9938's R9
 * IL: the even field's lines, the odd field's between them; else each line is shown twice
 * by who shows it, as tall as the 256-wide modes' pixels). */
CORE_INLINE unsigned tms_picture_rows(const Tms9918 *tms)
{
    return tms->interlaced ? 2u * tms_picture_height(tms) : tms_picture_height(tms);
}

/* How many colors the chip's pictures have: 16, 64, 512 or 4096. */
CORE_INLINE unsigned tms_color_count(const Tms9918 *tms)
{
    return tms->chip->gg ? 4096u : tms->chip->v99 ? 512u : tms->chip->sega ? 64u : 16u;
}

/* A picture's color as 0x00RRGGBB. The TMS chips: the data manual's table
 * 2-3 (Y, R-Y, B-Y; no color at 0.47) converted by BT.601 with the color
 * differences at half scale; the Sega chips: 2 bits a gun (0, 55h, AAh,
 * FFh), the 315-5378 4 (11h a step); the V9938: 3 bits a gun (GGGRRRBBB),
 * its levels evenly apart. */
uint32_t tms_color_rgb(const Tms9918 *tms, unsigned color);

/* tms_color_rgb's, without a chip: a TMS9918's color (0-15), a Sega chip's
 * (6 bits, BBGGRR), the 315-5378's (12 bits, BBBBGGGGRRRR). */
uint32_t tms_tms9918_rgb(unsigned color);
uint32_t tms_sega_rgb(unsigned color);
uint32_t tms_gg_rgb(unsigned color);

/* The last complete picture as 0x00RRGGBB (tms_picture_width columns, tms_picture_rows
 * rows), `stride` pixels a row. */
void tms_picture_rgb(const Tms9918 *tms, uint32_t *pixels, int stride);

/* A part of it: `width` columns from `x`, `height` rows from `y` (inside tms_picture_rgb's). */
void tms_picture_rgb_area(const Tms9918 *tms, unsigned x, unsigned y, unsigned width,
                          unsigned height, uint32_t *pixels, int stride);

CORE_EXTERN_C_END

#endif /* EMU_TMS9918_TMS9918_H */
