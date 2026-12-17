/*
 * emu/c64/c64_vic.h - The VIC-II by the cycle (19 §4, D-137).
 *
 * The chip as Christian Bauer's description has it: each cycle a φ1
 * access (sprite pointers and data, the refresh, the graphics, idle reads)
 * and, on a badline's c-accesses and a sprite's s-accesses, the φ2 one
 * too, BA falling three cycles before; the counters VC, VCBASE, RC and
 * VMLI with the display and idle states; the sprites' DMA, MC and MCBASE
 * and their Y expansion's flip-flop; the main and vertical border
 * flip-flops compared at their X and Y; collisions and the raster IRQ.
 *
 * The chip is data (C64VicChip): lines, cycles a line, the X of each
 * cycle. Sprite n's pointer is read in cycle cycles - 5 + 2n (past the
 * line's end: the next line's), the sprites' rules of cycles 55, 56 and
 * 58 move with it; the refresh (11-15), the c- (15-54) and g-accesses
 * (16-55) are the same on every chip.
 *
 * The pixels: each cycle the sequencer draws the eight pixels of the cycle
 * before, with the registers as they are then (a g-access's data reaches
 * the screen 8 to 15 pixels later: column 0 at X 24 + XSCROLL). The
 * picture is color indices, the border a television shows (C64VicChip's
 * window), completed at its last line and kept until the next.
 *
 * Time: c64_vic_run steps the cycles before a time; the machine runs it
 * through a cycle before the CPU's access in it (φ1 comes first).
 * c64_vic_next_ba foresees the next cycle BA is low, from a copy of the
 * chip run ahead without drawing; c64_vic_irq_at the raster IRQ's.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_C64_C64_VIC_H
#define EMU_C64_C64_VIC_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define C64_VIC_REGISTERS  0x40u
#define C64_VIC_COLUMNS    40u
#define C64_VIC_SPRITES    8u
#define C64_VIC_MAX_CYCLES 65u
#define C64_PICTURE_WIDTH  384u
#define C64_PICTURE_LINES  272u    /* the most lines a chip's picture has */

/* The interrupt register's flags ($D019). */
#define C64_VIC_IRQ_RASTER 0x01u
#define C64_VIC_IRQ_MBC    0x02u   /* sprite-data collision */
#define C64_VIC_IRQ_MMC    0x04u   /* sprite-sprite collision */
#define C64_VIC_IRQ_LP     0x08u

typedef struct C64VicChip {
    const char *name;            /* "6569" */
    uint16_t    lines;           /* 312 */
    uint8_t     cycles;          /* a line's: 63 */
    uint16_t    first_x;         /* cycle 1's X */
    uint16_t    x_wrap;          /* X runs below it (1F8h on the 6569, 200h) */
    uint8_t     repeat;          /* the cycle whose X is the one before's again (0: none) */
    uint16_t    top;             /* the picture's first line ... */
    uint16_t    picture_lines;   /* ... and how many (wrapping past the last) */
    uint16_t    left;            /* the picture's first X */
} C64VicChip;

extern const C64VicChip c64_vic_6569;     /* PAL; the 8565 the same */
extern const C64VicChip c64_vic_6567r8;   /* NTSC; the 8562 the same */

typedef struct C64VicSprite {
    bool     display;
    bool     expand;             /* the Y expansion's flip-flop */
    uint8_t  mc, mcbase;
    uint8_t  pointer;
    uint32_t data;               /* the three bytes fetched, first the highest */
    uint32_t shift;              /* what is being drawn ... */
    int      pos;                /* ... its pixels drawn (-1: none) */
} C64VicSprite;

typedef struct C64Vic {
    const C64VicChip *chip;
    uint8_t  reg[C64_VIC_REGISTERS];   /* as written */
    /* Memory: the machine's RAM (64 KB), the characters' ROM (4 KB, seen at 1000h-1FFFh of
     * banks 0 and 2) and the color RAM (1 KB, the low nibbles); the bank's base. */
    const uint8_t *ram;
    const uint8_t *chargen;
    const uint8_t *color;
    const uint8_t *ultimax;      /* Ultimax: the cartridge's ROMH, seen at 3000h-3FFFh of each
                                  * bank (no characters' ROM then); NULL: not */
    uint16_t bank;
    /* Time: the next cycle to run, its line and cycle (1 to cycles). */
    EmuTime  now;
    unsigned line, cycle;
    uint8_t  bus;                /* the last φ1 read: the data bus a CPU's open read sees */
    /* Each cycle (1 to cycles) as the chip's tables have it: its X, the sprite whose pointer
     * (p) or last data (s) it reads (-1: none), the sprites whose BA it is in, the sprites'
     * rules it applies (c64_vic.c's RULE_*). */
    uint16_t x_of[C64_VIC_MAX_CYCLES + 1];
    int8_t   p_sprite[C64_VIC_MAX_CYCLES + 1];
    int8_t   s_sprite[C64_VIC_MAX_CYCLES + 1];
    uint8_t  ba_sprites[C64_VIC_MAX_CYCLES + 1];
    uint8_t  rules[C64_VIC_MAX_CYCLES + 1];
    /* The control. */
    bool     den_seen, badline, display, ba;
    unsigned badline_from;       /* the cycle this line's badline began (c-accesses $FF before
                                    BA had been low three cycles) */
    unsigned vc, vcbase, rc, vmli;
    uint8_t  refresh;
    uint8_t  irq;                /* $D019's flags */
    uint8_t  collide_ss, collide_sd;   /* $D01E, $D01F */
    uint8_t  matrix[C64_VIC_COLUMNS], colors[C64_VIC_COLUMNS];   /* the c-accesses' */
    uint8_t  gfx[C64_VIC_COLUMNS], gchar[C64_VIC_COLUMNS], gcolor[C64_VIC_COLUMNS];
    C64VicSprite sprite[C64_VIC_SPRITES];
    uint8_t  dma;                /* the sprites' DMA on, a bit each */
    uint8_t  shifting;           /* the sprites being drawn, a bit each */
    bool     main_border, vertical_border;
    /* The picture: drawn into `frame`, completed into `picture`. */
    uint8_t *frame, *picture;
    uint64_t pictures;
    EmuTime  picture_at;
    bool     draw;               /* false in a copy run ahead */
} C64Vic;

/* The chip `chip` reading `ram`, `chargen` and `color`; switched on (c64_vic_reset). False if
 * the pictures cannot be allocated. */
bool c64_vic_init(C64Vic *vic, const C64VicChip *chip, const uint8_t *ram,
                  const uint8_t *chargen, const uint8_t *color);
void c64_vic_fini(C64Vic *vic);

/* Registers cleared, line 0's first cycle at `now`. */
void c64_vic_reset(C64Vic *vic, EmuTime now);

/* Runs the cycles before `until`. */
void c64_vic_run(C64Vic *vic, EmuTime until);

/* The bank (CIA 2's port A bits 0-1: 3 is 0000h), from the next cycle. */
void c64_vic_set_bank(C64Vic *vic, uint16_t base);

/* Register `reg` (0-3Fh) read and written by the CPU (the chip run through its cycle). */
uint8_t c64_vic_read(C64Vic *vic, unsigned reg);
void    c64_vic_write(C64Vic *vic, unsigned reg, uint8_t value);
uint8_t c64_vic_peek(const C64Vic *vic, unsigned reg);

/* /IRQ low (a flag set and enabled). */
CORE_INLINE bool c64_vic_irq(const C64Vic *vic)
{
    return (vic->irq & vic->reg[0x1A] & 0x0Fu) != 0;
}

/* The next cycle at or after the chip's `now` that BA is low in, run ahead up to `horizon`
 * cycles (`now` + horizon if not by then). */
EmuTime c64_vic_next_ba(const C64Vic *vic, unsigned horizon);

/* The cycle the raster IRQ's flag is next set in, or EMU_TIME_NEVER (its line past the
 * chip's last). */
EmuTime c64_vic_raster_at(const C64Vic *vic);

/* A frame's cycles. */
CORE_INLINE uint32_t c64_vic_frame_cycles(const C64Vic *vic)
{
    return (uint32_t)vic->chip->lines * vic->chip->cycles;
}

CORE_EXTERN_C_END

#endif /* EMU_C64_C64_VIC_H */
