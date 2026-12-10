/*
 * emu/nes/nes_ppu.h - The NES's PPU: the 2C02, the 2C07 and the UA6538
 * (18 §4, D-109).
 *
 * The chip by the dot: a line is 341 dots (the NTSC chip's pre-render
 * line one less on odd frames while it renders), 262 lines (NTSC) or 312
 * (PAL, Dendy), lines 0-239 the picture, the vertical blank from line 241
 * (291 on the Dendy) to the pre-render line, the frame's last.
 *
 * Its memory (the PPU's 16 KB): 0000h-1FFFh the pattern tables, the
 * cartridge's CHR in 1 KB pages (nes_ppu_map_chr: ROM, or RAM with a
 * write side); 2000h-2FFFh the four nametables, 1 KB pages the
 * cartridge wires to the 2 KB of VRAM or its own (nes_ppu_map_nt: a
 * write side, or none: writes ignored), mirrored at
 * 3000h-3EFFh; 3F00h-3FFFh the 32 bytes of palette. OAM is 256 bytes.
 *
 * Registers 2000h-2007h: PPUCTRL, PPUMASK, PPUSTATUS, OAMADDR, OAMDATA,
 * PPUSCROLL, PPUADDR, PPUDATA, with the internal v, t, x and w (scroll
 * splits as on the chip), PPUDATA's read buffer (a read within 6 dots of
 * the last ignored: the bus's byte, as two in a row), and the I/O latch
 * whose bits decay to 0 when not refreshed for about 600 ms (open bus).
 *
 * Rendering: the background fetched a tile at a time (nametable,
 * attribute, pattern bytes at their dots, v's increments at theirs: coarse
 * X every 8 dots, fine Y at dot 256, v's horizontal bits from t at 257,
 * its vertical bits at 280-304 of the pre-render line), drawn through
 * fine X; the sprites evaluated at dot 65 for the next line (8 a line
 * from a mask of those in range, built from OAM once it or the sprites'
 * height changed; the overflow flag with the chip's diagonal search after
 * the eighth),
 * fetched at dots 257-320, 8 x 8 or 8 x 16; sprite 0 hit at its pixel
 * (not at x = 255, nor in a clipped left column); priorities.
 *
 * Two paths (18 §3). The fast one (nes_ppu.c): nes_ppu_sync brings the
 * chip up to a time, spans of dots at once (a line's tiles and pixels in
 * loops); everything the CPU can see (the status flags, the data port, the
 * NMI's edges) comes from state that only register accesses change, and
 * every access syncs first, so the result is the same as a chip run dot by
 * dot. The exact one (nes_ppu_exact.c): the chip by the half dot (its
 * shift registers, the sprites' evaluation and units, the address bus and
 * its octal latch, PPUDATA's and PPUMASK's sequencing, OAM's corruption),
 * TriCNES's behavior, for a line the fast path cannot take: rendering
 * turned on or off within it, PPUDATA or OAMDATA read or PPUDATA written
 * while rendering, PPUADDR's second write while fetching, the evaluation
 * from an OAMADDR other than 0. The line is run again from its start (kept
 * at its dot 0, with its accesses) by the dot, and the next line on which
 * nothing is left that only the chip's state holds goes back to the fast
 * path.
 *
 * The NMI: the edges of (vertical blank flag AND PPUCTRL bit 7) are kept
 * with their times (nes_ppu_take_nmi); nes_ppu_next_nmi says when the next
 * one comes if nothing changes, for the machine's scheduler. Reading
 * PPUSTATUS one dot before the flag is set keeps it and the NMI from
 * coming that frame (an edge the line loses again before the CPU samples
 * it is the machine's to drop). The odd frame's skip is decided at the
 * pre-render line's dot 339.
 *
 * A12 (nes_ppu_watch_a12), for a mapper that counts its rises (the
 * MMC3): the pattern tables' address line as the fetches drive it at
 * their dots (NESdev's frame timing), or as v drives it while the chip
 * does not render (PPUADDR's second write, PPUDATA's accesses); a rise
 * counts after 10 dots low (the MMC3's filter). Each one counted is given
 * with its time as the chip runs; nes_ppu_a12_rise_at says when the nth
 * comes if nothing changes, for the IRQ the mapper sets (a12_dirty: what
 * that depends on changed; on the exact path, none foreseen: asked again
 * a dot on).
 *
 * The picture: 256 x 240, each pixel the palette's 6-bit color with the
 * three emphasis bits above it (bit 6 red, 7 green, 8 blue, whichever
 * PPUMASK bits the chip has them at); greyscale applied. nes_ppu_picture_rgb
 * converts, from colors computed from the chip's composite signal
 * (nes_color.c).
 *
 * Thread-safety: none; the machine's thread.
 */
#ifndef EMU_NES_NES_PPU_H
#define EMU_NES_NES_PPU_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define NES_PICTURE_WIDTH  256u
#define NES_PICTURE_HEIGHT 240u
#define NES_DOTS           341u       /* a line's dots */
#define NES_COLORS         512u       /* 64 colors x 8 emphases */

/* PPUCTRL */
#define NES_CTRL_NAMETABLE 0x03u
#define NES_CTRL_INC32     0x04u
#define NES_CTRL_SPRITES   0x08u      /* the sprites' 8 x 8 patterns at 1000h */
#define NES_CTRL_TILES     0x10u      /* the background's at 1000h */
#define NES_CTRL_TALL      0x20u      /* sprites 8 x 16 */
#define NES_CTRL_NMI       0x80u
/* PPUMASK */
#define NES_MASK_GREY      0x01u
#define NES_MASK_TILES_LEFT   0x02u
#define NES_MASK_SPRITES_LEFT 0x04u
#define NES_MASK_TILES     0x08u
#define NES_MASK_SPRITES   0x10u
#define NES_MASK_RENDER    (NES_MASK_TILES | NES_MASK_SPRITES)
/* PPUSTATUS */
#define NES_STATUS_OVERFLOW 0x20u
#define NES_STATUS_HIT      0x40u
#define NES_STATUS_VBLANK   0x80u

/* A PPU as data. */
typedef struct NesPpuChip {
    const char *name;           /* "2C02" */
    uint16_t    lines;          /* a frame's: 262, 312 */
    uint16_t    vblank_line;    /* where the vertical blank starts: 241, 291 */
    bool        odd_skip;       /* odd frames' pre-render line a dot shorter while rendering */
    bool        pal;            /* PAL video: the colors' phase alternates line by line */
    bool        swap_emphasis;  /* PPUMASK bit 5 green and bit 6 red (the 2C02's other way) */
    double      hue;            /* the colors' phase against the 2C02's, degrees */
    /* Lines [refresh_from, refresh_to) of the blank refresh OAM while rendering is on (the
     * 2C07's 265-310, its blank being long): OAMADDR steps every 2 dots; 0, 0: none. */
    uint16_t    refresh_from, refresh_to;
} NesPpuChip;

extern const NesPpuChip nes_ppu_2c02;     /* NTSC: the NES, the Famicom */
extern const NesPpuChip nes_ppu_2c07;     /* PAL */
extern const NesPpuChip nes_ppu_ua6538;   /* the Dendy's */

/* A rise of A12 counted at `when` (nes_ppu_watch_a12). */
typedef void (*NesA12Fn)(void *user, EmuTime when);

#define NES_PPU_LINE_DOT 4u   /* the line's dot a line counter sees it at (the MMC5's) */

/* A line's start (nes_ppu_watch_lines). */
typedef void (*NesLineFn)(void *user, unsigned line, unsigned lines, bool rendering,
                          EmuTime when);

/* A12 on the PPU's bus: its level and when it last fell. */
typedef struct NesA12 {
    bool    high;
    EmuTime fall;
} NesA12;

/* A sprite's pixel on the line (spr_line): 0 none, else the palette index (10h-1Fh) with
 * these bits. */
#define NES_SPR_BEHIND 0x20u
#define NES_SPR_ZERO   0x40u

/* A sprite unit: a sprite fetched for the line, as the chip draws it. */
typedef struct NesPpuSprite {
    uint8_t lo, hi;               /* its pattern's planes, the next pixel's bits in bit 7 */
    uint8_t attr;                 /* its attributes */
    uint8_t counter;              /* dots until it draws (its X when fetched) */
} NesPpuSprite;

/* PPUDATA's access as the chip sequences it (exact path): a latch chain each, its set-reset
 * latch set as the CPU's access ends. */
typedef struct NesPpuDataPort {
    bool    sr;                   /* its set-reset latch */
    bool    chain[5];             /* the latches it ripples through */
    bool    go;                   /* reading: the read now; writing: the write (DB_PAR) */
    bool    ale;                  /* its address latched */
} NesPpuDataPort;

/* The exact path's state (nes_ppu_exact.c): what the fast path keeps as a line's pixels, the
 * chip keeps as shift registers, latches and buses. */
typedef struct NesPpuExact {
    /* The background: the shift registers, the attribute's latch, a fetch's byte. */
    uint16_t bg_lo, bg_hi;
    uint8_t  at_lo, at_hi, at_latch;
    uint8_t  pat_hi;
    uint8_t  fetched;             /* the byte read */
    uint8_t  commit;              /* COMMIT_*: what the second half stores */
    uint16_t par;                 /* the pattern address register */
    uint16_t bus;                 /* the address bus (A0-A7 shared with the data) */
    uint8_t  octal;               /* the octal latch: A0-A7 as memory sees them */
    bool     ale, read;           /* the bus's address latched, a read, this dot */
    /* The sprites' evaluation and fetches. */
    uint8_t  oam_in, oam_buffer, oam_latch;   /* OAM's byte: in, buffered, as 2004h reads */
    uint8_t  tick;                /* the evaluation's byte of a sprite (0 Y, 3 X) */
    bool     nine;                /* a ninth sprite found */
    bool     wrapped;             /* OAMADDR wrapped in the evaluation */
    bool     odd_off;             /* rendering went off on an odd dot of the evaluation */
    uint8_t  pattern, attr;       /* the fetched sprite's tile and attributes */
    uint16_t offset;              /* its row: the line less its Y */
    uint8_t  oam2_reset;          /* half dots until the secondary address resets */
    /* PPUMASK as it takes effect. */
    bool     shown;               /* rendering at the dot's start (the evaluation's) */
    uint8_t  mask_next, mask_delay, off_delay;
    bool     was_on;              /* rendering when PPUMASK was written */
    uint8_t  renders;             /* dots rendering, up to 5 (the scroll's increments) */
    bool     off_now;             /* rendering just turned off (OAM's corruption) */
    /* PPUADDR's second write, PPUDATA's accesses. */
    uint8_t  addr_delay;
    uint16_t addr_t, addr_v;
    bool     copy_v;
    NesPpuDataPort data_read, data_write;
    bool     blank;               /* the data port's view: not rendering */
    bool     palette_on;          /* its access goes to the palette */
    bool     step, step_latch;    /* v moves on */
    uint8_t  write_data;
    /* Where it is. */
    bool     skipped;             /* line 0 after the odd frame's skipped dot */
    bool     half;                /* the last dot's second half not run */
    bool     held;                /* a line the fast path cannot take (rendering toggled ...) */
} NesPpuExact;

/* What a line changes that a replay from its start restores (nes_ppu_exact.c). */
typedef struct NesPpuLineStart {
    bool     valid;
    uint8_t  ctrl, mask, status, oam_addr, x, buffer, tile, attr, pat_lo;
    uint16_t v, t;
    bool     w;
    uint8_t  bg[16];
    uint8_t  sec[32];
    NesPpuSprite unit[8];
    uint8_t  oam2_addr;
    bool     oam2_full, zero_next, zero_cur;
    NesA12   a12;
    const uint8_t *chr[8];
    uint8_t *chr_write[8];
    const uint8_t *nt[4];
    uint8_t *nt_write[4];
    const uint8_t *latch_page[2][2];
    uint8_t  chr_latch[2], latch_rows;
    bool     latched;
    const uint8_t *spr_chr[8];
    bool     spr_split;
    const uint8_t *ex_ram, *ex_chr;
    uint8_t  ex_byte;
} NesPpuLineStart;

/* An access of the line kept for its replay. */
typedef struct NesPpuAccess {
    EmuTime  time;
    uint8_t  kind;                /* ACCESS_*: a register read or write, a page mapped */
    uint8_t  reg, value;
    const uint8_t *read;          /* a page's */
    uint8_t *write;
} NesPpuAccess;

#define NES_PPU_ACCESSES 64u

typedef struct NesPpu {
    const NesPpuChip *chip;
    uint32_t div;                 /* master ticks a dot */
    /* Memory. */
    const uint8_t *chr[8];        /* the pattern tables' 1 KB pages */
    uint8_t       *chr_write[8];  /* their write sides (NULL: ROM) */
    const uint8_t *nt[4];         /* the nametables' 1 KB pages */
    uint8_t       *nt_write[4];   /* their write sides (NULL: writes ignored) */
    uint8_t  vram[0x800];         /* the console's 2 KB for them (CIRAM) */
    uint8_t  palette[32];         /* 6 bits each; 10h, 14h, 18h, 1Ch the same as 00h, ... */
    uint8_t  oam[256];            /* written through the registers or nes_ppu_poke_oam */
    /* Registers. */
    uint8_t  ctrl, mask, status, oam_addr;
    uint16_t v, t;                /* the address and its latch: yyy NN YYYYY XXXXX */
    uint8_t  x;                   /* fine X */
    bool     w;                   /* the second write of PPUSCROLL and PPUADDR */
    uint8_t  buffer;              /* PPUDATA's read buffer */
    EmuTime  data_read;           /* PPUDATA's last read that took effect (NEVER: none) */
    uint8_t  latch;               /* the I/O latch (open bus) ... */
    uint64_t latch_frame[8];      /* ... the frame each bit was last refreshed with a 1 */
    /* Where it is: the next dot to run and when it starts. */
    uint16_t line, dot;
    bool     odd;                 /* an odd frame */
    bool     skip;                /* its last dot skipped (decided at the pre-render's 339) */
    EmuTime  time;
    uint64_t frame;               /* frames begun */
    uint64_t pictures;            /* pictures completed (line 239 done) */
    EmuTime  picture_at;          /* when the last one was */
    /* The NMI. */
    bool     suppress;            /* PPUSTATUS read a dot before the flag: none this frame */
    EmuTime  nmi_edge;            /* an edge not taken yet (EMU_TIME_NEVER) */
    /* The background: the line's tiles' pixels (palette indices, 0 transparent), slots
     * 0-1 fetched on the line before, 2-33 on this one; fine X picks where they start. */
    uint8_t  bg[34 * 8 + 8];
    uint8_t  tile, attr, pat_lo;  /* a tile's fetches so far */
    /* The sprites: each line's in range (bit n sprite n), built from OAM when it or the
     * sprites' height changed ... */
    uint64_t in_range[NES_PICTURE_HEIGHT];
    bool     in_range_valid;
    /* ... the line's evaluation (for the next line) ... */
    uint8_t  sec[32];             /* secondary OAM: the sprites found, FFh, the last Y read */
    uint16_t overflow_dot;        /* the dot the overflow flag is set at (0: none) */
    uint8_t  oam2_addr;           /* the secondary OAM's address ... */
    bool     oam2_full;           /* ... and its wrap (it stays: the evaluation only reads) */
    bool     zero_next, zero_cur; /* sprite 0 the first of the next line's, this line's */
    /* ... the units fetched, and the pixels they draw, this line's and the next's. */
    NesPpuSprite unit[8];
    uint8_t  spr[2][NES_PICTURE_WIDTH + 8];   /* 8 for a sprite past the right edge */
    bool     spr_any[2];
    uint8_t  spr_cur;             /* spr[spr_cur] is this line's */
    /* OAM's corruption: rendering turned off in a line corrupts a row of it (8 bytes, from
     * the secondary address then) as rendering is on again. */
    bool     corrupt;
    uint8_t  corrupt_row;
    bool     corrupt_off;         /* turned off, the row not known yet */
    /* The exact path: the chip by the half dot for the lines the fast path cannot take
     * (nes_ppu_exact.c), from the line's start again with its accesses. */
    bool     exact;
    NesPpuExact ex;
    NesPpuLineStart start;
    NesPpuAccess accesses[NES_PPU_ACCESSES];
    unsigned access_count;
    EmuTime  replayed;            /* a replay's end: rises and edges before it given already */
    /* A12, for a mapper that counts its rises. */
    NesA12Fn a12_rise;            /* NULL: not watched */
    void    *a12_user;
    NesA12   a12;
    uint16_t a12_next;            /* the line's dot it may change at next (0: not known) */
    bool     a12_dirty;           /* what the rises to come depend on changed */
    /* Colors: the palette with greyscale and emphasis, by palette index. */
    uint16_t colors[32];
    uint16_t picture[NES_PICTURE_HEIGHT][NES_PICTURE_WIDTH];
    uint32_t rgb[NES_COLORS];     /* the chip's colors (nes_color_table) */
    uint64_t spread[256];         /* a pattern byte's bits as a byte each, left first */
    /* The MMC2's and MMC4's latches (nes_ppu_latch_chr). */
    bool           latched;
    const uint8_t *latch_page[2][2];  /* each half's 4 KB for latch FDh and FEh */
    uint8_t        chr_latch[2];      /* each half's latch: 0 FDh, 1 FEh */
    uint8_t        latch_rows;        /* bit h: half h's latch set by any row (else row 0) */
    /* The sprites' own pattern pages (the MMC5's, nes_ppu_map_sprite_chr). */
    bool           spr_split;
    const uint8_t *spr_chr[8];
    /* Each line's start, for a mapper that counts lines (the MMC5's). */
    NesLineFn      line_fn;
    void          *line_user;
    /* The MMC5's extended attributes (nes_ppu_ex_attributes): NULL, none. */
    const uint8_t *ex_ram, *ex_chr;
    uint32_t       ex_mask;
    uint8_t        ex_byte;           /* the tile's, read with its nametable entry */
} NesPpu;

/* A PPU of `chip` whose dot is `ticks_per_dot` master ticks; nothing mapped. */
void nes_ppu_init(NesPpu *ppu, const NesPpuChip *chip, uint32_t ticks_per_dot);

/* Power on at `now`: the registers, OAM, palette and latch cleared, the frame starting
 * (line 0, an even frame). */
void nes_ppu_power_on(NesPpu *ppu, EmuTime now);

/* /RESET at `now` (the console's button): PPUCTRL, PPUMASK, w and the buffer cleared. */
void nes_ppu_reset(NesPpu *ppu, EmuTime now);

/* The memory: CHR page `page` (0-7) and nametable `quarter` (0-3), 1 KB each. */
void nes_ppu_map_chr(NesPpu *ppu, unsigned page, const uint8_t *read, uint8_t *write);
void nes_ppu_map_nt(NesPpu *ppu, unsigned quarter, const uint8_t *read, uint8_t *write);

/* The MMC2's and MMC4's latches: each pattern table's half (`pages[h][0]` and `[h][1]`, 4 KB
 * of ROM each, NULL: no latches) seen as its latch says, which the chip sets itself when it
 * reads the high plane of tile FDh (to 0) or FEh (to 1) in that half: any of its rows where
 * `any_row`'s bit h is set, else row 0 only (the MMC2's first half). The latches FEh when
 * they start. */
void nes_ppu_latch_chr(NesPpu *ppu, const uint8_t *pages[2][2], unsigned any_row);

/* The sprites' pattern pages apart from the background's (`pages`, 8 of 1 KB; NULL: the
 * same, as on every mapper but the MMC5 with tall sprites). */
void nes_ppu_map_sprite_chr(NesPpu *ppu, const uint8_t *const *pages);

/* The MMC5's extended attributes: each background tile's palette (bits 7-6) and 4 KB of
 * pattern table (bits 5-0, in `chr`, wrapped by `mask`) from `ram`'s byte at its nametable
 * entry's offset; the sprites' as they were. `ram` NULL: none. */
void nes_ppu_ex_attributes(NesPpu *ppu, const uint8_t *ram, const uint8_t *chr, uint32_t mask);

/* Each line's start given to `fn` (NULL: none, no cost): the line of `lines`, whether
 * PPUMASK renders, the time of its dot 4 (where the MMC5 sees it). It may map pages. */
void nes_ppu_watch_lines(NesPpu *ppu, NesLineFn fn, void *user);

/* A12's counted rises given to `rise` (NULL: none, no cost). */
void nes_ppu_watch_a12(NesPpu *ppu, NesA12Fn rise, void *user);

/* When the `count`th counted rise of A12 from now comes if nothing changes; EMU_TIME_NEVER if
 * none comes before `*horizon` (a frame on: to be asked again then; EMU_TIME_NEVER: never,
 * the chip not rendering). */
EmuTime nes_ppu_a12_rise_at(NesPpu *ppu, unsigned count, EmuTime *horizon);

/* Brings the chip up to `now`: every dot that starts before it run. */
void nes_ppu_sync(NesPpu *ppu, EmuTime now);

/* A register (0-7: 2000h-2007h) read or written by the CPU at `now` (synced first). */
uint8_t nes_ppu_read(NesPpu *ppu, unsigned reg, EmuTime now);
void    nes_ppu_write(NesPpu *ppu, unsigned reg, uint8_t value, EmuTime now);

/* A register as a read would give it, without its effects (a debugger's). */
uint8_t nes_ppu_peek(const NesPpu *ppu, unsigned reg);

/* The PPU's memory (0000h-3FFFh) without effects, and written (a debugger's). */
uint8_t nes_ppu_peek_memory(const NesPpu *ppu, uint16_t address);
void    nes_ppu_poke_memory(NesPpu *ppu, uint16_t address, uint8_t value);

/* OAM byte `index` written (a debugger's, a test's). */
void nes_ppu_poke_oam(NesPpu *ppu, uint8_t index, uint8_t value);

/* An NMI edge the chip has made and not given yet: its time, taken. */
CORE_INLINE bool nes_ppu_take_nmi(NesPpu *ppu, EmuTime *when)
{
    if (ppu->nmi_edge == EMU_TIME_NEVER) {
        return false;
    }
    *when = ppu->nmi_edge;
    ppu->nmi_edge = EMU_TIME_NEVER;
    return true;
}

/* The NMI line's level: the vertical blank's flag and PPUCTRL's bit 7. */
CORE_INLINE bool nes_ppu_nmi_line(const NesPpu *ppu)
{
    return (ppu->ctrl & NES_CTRL_NMI) && (ppu->status & NES_STATUS_VBLANK);
}

/* When the next NMI edge comes if no register changes (EMU_TIME_NEVER: none). */
EmuTime nes_ppu_next_nmi(const NesPpu *ppu);

/* When frame line `line`'s dot `dot` of this frame starts, or of the next if it is past
 * (as nes_ppu_next_nmi counts, the odd frame's dot included). */
EmuTime nes_ppu_time_of(const NesPpu *ppu, unsigned line, unsigned dot);

/* The master ticks of a frame (an even one). */
CORE_INLINE uint64_t nes_ppu_frame_ticks(const NesPpu *ppu)
{
    return (uint64_t)ppu->chip->lines * NES_DOTS * ppu->div;
}

/* The chip's colors, by a picture's color (9 bits: emphasis, color), as 0x00RRGGBB: computed
 * from its composite signal (NESdev's NTSC video page: the levels, the square wave's phase
 * by the hue, the emphasis's attenuation), decoded as a TV's YUV (nes_color.c). */
void nes_color_table(const NesPpuChip *chip, uint32_t rgb[NES_COLORS]);

/* The picture as 0x00RRGGBB, NES_PICTURE_WIDTH x NES_PICTURE_HEIGHT, `stride` pixels a row. */
void nes_ppu_picture_rgb(const NesPpu *ppu, uint32_t *pixels, int stride);

CORE_EXTERN_C_END

#endif /* EMU_NES_NES_PPU_H */
