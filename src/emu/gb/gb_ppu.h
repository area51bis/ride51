/*
 * emu/gb/gb_ppu.h - The Game Boy's PPU (23 §4, D-147).
 *
 * Its registers (FF40h-FF4Bh but DMA's FF46h), its time and its picture.
 * A line is 456 dots, a frame 154 lines (70 224 dots). As the CPU reads
 * a line of 0-143 (its accesses at their cycles' start): its first 4 dots
 * mode 0 (LY already the new line, LY = LYC not yet compared), mode 2 to
 * dot 84 (OAM scanned), mode 3 to dot 253, longer by SCX's fine scroll,
 * the window's 6 and each sprite's fetch (Pan Docs' rules), mode 0 to the
 * line's end; lines 144-153 mode 1 from line 144's dot 4. Line 153's LY
 * is 0 from its dot 4. The CPU is locked out till mode 3's end: of OAM's
 * reads from dot 0, its writes from dot 4 (but dots 80-83); of VRAM's
 * reads from dot 80, its writes from 84. (mooneye's ppu tests.)
 *
 * STAT's interrupt is one line ORed from its enabled sources (mode 0, 1,
 * 2, LY = LYC): it raises IF on the line's rise only. Mode 0's source
 * rises 3 dots after mode 0 reads; mode 2's also as VBlank starts. VBlank's
 * interrupt at line 144's dot 4. Both are told ahead (gb_ppu_vblank_at,
 * gb_ppu_stat_at) for the CPU's IF; the machine asks again after each and
 * after a write that moves them (the registers, OAM).
 *
 * The Color (gb_ppu_set_color): VRAM's second bank holds the maps' tile
 * attributes (palette, the tile's bank, flips, priority over sprites);
 * two palette RAMs of 8 palettes of 4 15-bit colors (BCPS/BCPD, OCPS/OCPD
 * at FF68h-FF6Bh: an index that may count on, CPU locked out in mode 3);
 * sprites' own palette and bank; LCDC bit 0 the background's priority
 * (it never hides it); sprites over each other by OAM's order (OPRI 0).
 * In its DMG mode (a monochrome cartridge), the shades of BGP, OBP0 and
 * OBP1 index the first palettes' colors.
 *
 * The picture: each line drawn as its mode 3 starts (the sprites chosen,
 * their pixels fetched: VRAM and OAM are locked till its end), its pixels
 * pushed at their dots by the FIFO's timing (the first fetch, the fine
 * scroll, the window's and the sprites' stalls); a register written
 * meanwhile (SCX, SCY, LCDC, BGP, OBP0, OBP1, WX) takes effect from the
 * next pixel pushed. Lazy: lines are drawn when time is synced (a
 * register, VRAM or OAM touched, an interrupt's time asked, a run's end).
 * The picture is shades 0-3 (the palettes applied), on the Color 15-bit
 * colors (red bits 0-4); the last complete one kept while the next is
 * drawn.
 *
 * The LCD switched on: line 0 goes on from its dot 4, without mode 2 (OAM
 * free till mode 3), that frame not shown (white); switched off, LY reads
 * 0, STAT's mode 0 and LY = LYC as it was (its interrupt source too: the
 * comparison stops), the picture white.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_GB_GB_PPU_H
#define EMU_GB_GB_PPU_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define GB_LINE_DOTS    456u
#define GB_LINES        154u
#define GB_FRAME_DOTS   (GB_LINE_DOTS * GB_LINES)
#define GB_SCREEN_W     160u
#define GB_SCREEN_H     144u
#define GB_MODE3_DOTS   172u
#define GB_SPRITES      40u
#define GB_LINE_SPRITES 10u

/* The registers by their offset from FF40h. */
#define GB_LCDC 0x0u
#define GB_STAT 0x1u
#define GB_SCY  0x2u
#define GB_SCX  0x3u
#define GB_LY   0x4u
#define GB_LYC  0x5u
#define GB_BGP  0x7u
#define GB_OBP0 0x8u
#define GB_OBP1 0x9u
#define GB_WY   0xAu
#define GB_WX   0xBu
#define GB_PPU_REGS 0xCu

#define GB_LCDC_ON 0x80u

#define GB_VRAM_BANK 0x2000u       /* the Color's second bank, after the first */
#define GB_CRAM_SIZE 64u

/* The Color's palette registers by their offset from FF68h. */
#define GB_BCPS 0x0u
#define GB_BCPD 0x1u
#define GB_OCPS 0x2u
#define GB_OCPD 0x3u

/* A line's drawing: its sprites' pixels, its timing. */
typedef struct GbPpuLine {
    EmuTime  first;                              /* pixel 0's dot, stalls left out */
    EmuTime  end;                                /* mode 3's end */
    unsigned drawn;                              /* the pixels pushed */
    int      window_x;                           /* where the window starts, or 256: none */
    bool     window_drawn;                       /* a pixel of the window pushed */
    unsigned stalls;
    uint8_t  stall_x[GB_LINE_SPRITES + 1u];      /* each stall's pixel ... */
    uint8_t  stall_dots[GB_LINE_SPRITES + 1u];   /* ... and its dots, by pixel */
    uint8_t  obj[GB_SCREEN_W];   /* sprites: color (0 none), 8 behind, the palette from bit 4 */
} GbPpuLine;

typedef struct GbPpu {
    uint8_t        reg[GB_PPU_REGS];   /* as written (STAT: its bits 3-6; LY unused) */
    const uint8_t *vram;               /* the machine's 8 KB (16 KB) ... */
    const uint8_t *oam;                /* ... and its 160 bytes */
    EmuTime        frame_at;           /* the current frame's start (the LCD on) */
    bool           first_frame;        /* the frame the LCD was switched on in */
    bool           equal_off;          /* LY = LYC as the LCD was switched off (kept) */
    unsigned       next_line;          /* the frame's lines drawn */
    bool           line_begun;         /* line next_line's mode 3 started (line) */
    bool           wy_hit;             /* LY reached WY this frame */
    unsigned       window_line;        /* the window's lines drawn this frame */
    GbPpuLine      line;
    bool           color;              /* a Color ... */
    bool           cgb_mode;           /* ... not in its DMG mode */
    uint8_t        opri;               /* OPRI: bit 0 sprites by X, else by OAM's order */
    uint8_t        cps[2];             /* BCPS, OCPS: the index, bit 7 counting on */
    uint8_t        cram[2][GB_CRAM_SIZE];   /* the background's palettes, the sprites' */
    uint64_t       pictures;           /* the frames completed */
    EmuTime        picture_at;         /* the last one's time */
    unsigned       shown;              /* screen[shown] the last complete picture */
    uint16_t       screen[2][GB_SCREEN_H][GB_SCREEN_W];
} GbPpu;

/* The PPU on the machine's VRAM and OAM (kept). */
void gb_ppu_init(GbPpu *ppu, const uint8_t *vram, const uint8_t *oam);

/* Power on: the registers zero but `lcdc`, the frame at `position` dots of a frame at
 * `now` (the boot's), with the LCD on if `lcdc` says so; the pictures white. */
void gb_ppu_power_on(GbPpu *ppu, uint8_t lcdc, uint32_t position, EmuTime now);

/* The Color (`color`), in its own mode (`cgb_mode`) or the DMG's, from `now`. */
void gb_ppu_set_color(GbPpu *ppu, bool color, bool cgb_mode, EmuTime now);

/* The Color's palette registers (GB_BCPS ... GB_OCPD) at `now`. */
uint8_t gb_ppu_read_color(GbPpu *ppu, unsigned reg, EmuTime now);
void    gb_ppu_write_color(GbPpu *ppu, unsigned reg, uint8_t value, EmuTime now);

/* Lines drawn and frames counted up to `now`. */
void gb_ppu_sync(GbPpu *ppu, EmuTime now);

/* A register (GB_LCDC ... GB_WX) read and written at `now`. */
uint8_t gb_ppu_read(GbPpu *ppu, unsigned reg, EmuTime now);
void    gb_ppu_write(GbPpu *ppu, unsigned reg, uint8_t value, EmuTime now);

/* Whether the CPU's read or `write` is locked out of VRAM, of OAM at `now` (synced: what
 * it writes after counts from then). */
bool gb_ppu_vram_locked(GbPpu *ppu, bool write, EmuTime now);
bool gb_ppu_oam_locked(GbPpu *ppu, bool write, EmuTime now);

/* The next HBlank's start (mode 0 of lines 0-143) after `after`, or EMU_TIME_NEVER (the LCD
 * off): the Color's HDMA. */
EmuTime gb_ppu_hblank_at(GbPpu *ppu, EmuTime after);

/* STAT's interrupt line at `now`. */
bool gb_ppu_stat_line(GbPpu *ppu, EmuTime now);

/* The next VBlank interrupt and the next rise of STAT's line after `after` (not at it),
 * or EMU_TIME_NEVER. */
EmuTime gb_ppu_vblank_at(GbPpu *ppu, EmuTime after);
EmuTime gb_ppu_stat_at(GbPpu *ppu, EmuTime after);

/* The last complete picture: GB_SCREEN_H rows of GB_SCREEN_W shades (0 the lightest), the
 * Color's colors. */
CORE_INLINE const uint16_t (*gb_ppu_picture(const GbPpu *ppu))[GB_SCREEN_W]
{
    return ppu->screen[ppu->shown];
}

CORE_EXTERN_C_END

#endif /* EMU_GB_GB_PPU_H */
