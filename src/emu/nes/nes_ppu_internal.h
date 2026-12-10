/*
 * emu/nes/nes_ppu_internal.h - Internals shared by the PPU's two paths: the fast one
 * (nes_ppu.c) and the exact one (nes_ppu_exact.c).
 */
#ifndef EMU_NES_NES_PPU_INTERNAL_H
#define EMU_NES_NES_PPU_INTERNAL_H

#include "emu/nes/nes_ppu.h"

#define VISIBLE_LINES 240u
#define EVALUATE_DOT  65u        /* the sprites' evaluation starts */
#define SPRITES_DOT   257u       /* their fetches start, 8 dots each */
#define NEXT_TILES    321u       /* the next line's first two tiles */
#define VERT_FROM     280u       /* the pre-render line copies t's vertical bits to v ... */
#define VERT_TO       305u       /* ... up to here */
#define LAST_DOT      340u       /* skipped on odd frames (odd_skip) */
#define A12_DOTS      10u        /* a rise of A12 counts after this many dots low */

#define V_COARSE_X 0x001Fu
#define V_COARSE_Y 0x03E0u
#define V_NT_X     0x0400u
#define V_NT_Y     0x0800u
#define V_FINE_Y   0x7000u
#define V_HORI     (V_COARSE_X | V_NT_X)
#define V_VERT     (V_COARSE_Y | V_NT_Y | V_FINE_Y)

/* The line's accesses kept for a replay (NesPpuAccess.kind). */
enum {
    ACCESS_READ,                 /* a register read */
    ACCESS_WRITE,                /* a register written */
    ACCESS_CHR,                  /* a pattern table's page mapped (reg: the page) */
    ACCESS_NT,                   /* a nametable's (reg: the quarter) */
    ACCESS_LATCH,                /* a latch's page (reg: half x 2 + latch, value: any_row) */
    ACCESS_SPR_CHR,              /* a sprites' page (reg: the page, value: split) */
    ACCESS_EX                    /* the extended attributes (reg 0: their RAM, 1: the CHR) */
};

CORE_FORCE_INLINE unsigned nes_ppu_pre_line(const NesPpu *p)
{
    return p->chip->lines - 1u;
}

/* A line the chip renders (or pre-renders) when PPUMASK says so. */
CORE_FORCE_INLINE bool nes_ppu_render_line(const NesPpu *p, unsigned line)
{
    return line < VISIBLE_LINES || line == nes_ppu_pre_line(p);
}

CORE_FORCE_INLINE unsigned nes_ppu_sprite_height(const NesPpu *p)
{
    return (p->ctrl & NES_CTRL_TALL) ? 16u : 8u;
}

CORE_FORCE_INLINE unsigned nes_ppu_palette_index(uint16_t address)
{
    unsigned i = address & 0x1Fu;
    return (i & 0x13u) == 0x10u ? i & 0x0Fu : i;   /* 10h, 14h, 18h, 1Ch: 00h, 04h, ... */
}

CORE_FORCE_INLINE uint8_t nes_ppu_chr_read(const NesPpu *p, unsigned address)
{
    return p->chr[(address >> 10) & 7u][address & 0x3FFu];
}

/* A background tile's pattern byte at `address` from its extended attribute's 4 KB. */
CORE_FORCE_INLINE uint8_t nes_ppu_ex_read(const NesPpu *p, unsigned address)
{
    return p->ex_chr[((uint32_t)(p->ex_byte & 0x3Fu) << 12 | (address & 0xFFFu)) & p->ex_mask];
}

/* The sprites' pattern pages: their own if they have them. */
CORE_FORCE_INLINE const uint8_t *const *nes_ppu_sprite_pages(const NesPpu *p)
{
    return p->spr_split ? p->spr_chr : p->chr;
}

CORE_FORCE_INLINE uint8_t nes_ppu_sprite_read(const NesPpu *p, unsigned address)
{
    return nes_ppu_sprite_pages(p)[(address >> 10) & 7u][address & 0x3FFu];
}

/* A latch's half shown as its latch says. */
void nes_ppu_latch_show(NesPpu *p, unsigned half);

/* The address the chip just read: a latch set if it is tile FDh's or FEh's high plane. */
CORE_FORCE_INLINE void nes_ppu_latch_read(NesPpu *p, unsigned address)
{
    unsigned low = address & 0x0FF8u, half = (address >> 12) & 1u, which = low == 0x0FE8u;
    if (!p->latched || address >= 0x2000u || (low != 0x0FD8u && low != 0x0FE8u) ||
        ((address & 7u) != 0 && !((p->latch_rows >> half) & 1u)) ||
        p->chr_latch[half] == which) {
        return;
    }
    p->chr_latch[half] = (uint8_t)which;
    nes_ppu_latch_show(p, half);
}

/* The PPU's memory below the palette (3F00h-3FFFh the nametables under it). */
CORE_FORCE_INLINE uint8_t nes_ppu_vram_read(const NesPpu *p, unsigned address)
{
    address &= 0x3FFFu;
    return address < 0x2000u ? nes_ppu_chr_read(p, address)
                              : p->nt[(address >> 10) & 3u][address & 0x3FFu];
}

CORE_FORCE_INLINE void nes_ppu_inc_x(NesPpu *p)
{
    if ((p->v & V_COARSE_X) == V_COARSE_X) {
        p->v = (uint16_t)((p->v & ~V_COARSE_X) ^ V_NT_X);
    } else {
        p->v++;
    }
}

/* A pattern byte mirrored (a sprite flipped horizontally). */
CORE_FORCE_INLINE uint8_t nes_ppu_flip(uint8_t b)
{
    b = (uint8_t)((b & 0xF0u) >> 4 | (b & 0x0Fu) << 4);
    b = (uint8_t)((b & 0xCCu) >> 2 | (b & 0x33u) << 2);
    return (uint8_t)((b & 0xAAu) >> 1 | (b & 0x55u) << 1);
}

/* Dots [from, to) of `line`: in the blank lines that refresh OAM (NesPpuChip.refresh_from),
 * rendering on, OAMADDR steps at each even dot but 0. */
CORE_FORCE_INLINE void nes_ppu_oam_refresh(NesPpu *p, unsigned line, unsigned from, unsigned to)
{
    if (line >= p->chip->refresh_from && line < p->chip->refresh_to &&
        (p->mask & NES_MASK_RENDER)) {
        unsigned steps = (to > 2u ? (to - 1u) / 2u : 0u) - (from > 2u ? (from - 1u) / 2u : 0u);
        p->oam_addr = (uint8_t)(p->oam_addr + steps);
    }
}

void     nes_ppu_inc_y(NesPpu *p);
uint16_t nes_ppu_color_of(const NesPpu *p, uint8_t entry);
void     nes_ppu_update_colors(NesPpu *p);
void     nes_ppu_palette_write(NesPpu *p, uint16_t address, uint8_t value);
/* The PPU's memory below the palette written. */
void     nes_ppu_vram_write(NesPpu *p, uint16_t address, uint8_t value);
/* The color of a pixel the chip does not render: the backdrop, or the palette entry v
 * points at. */
uint16_t nes_ppu_blank_color(const NesPpu *p);

/* The flags of dots [from, to) of the line (p->time dot `from`'s start): the vertical
 * blank's, the pre-render line's clearing; an NMI edge before `replayed` not given again. */
void nes_ppu_line_flags(NesPpu *p, unsigned from, unsigned to);
/* The line done: the next one starts (the frame's counts, the sprites' pixels swapped). */
void nes_ppu_next_line(NesPpu *p);
/* The units' pixels onto line pixels spr[which] (the fast path's from the exact one's). */
void nes_ppu_unit_pixels(NesPpu *p, unsigned which);
/* A12 driven to `high` at `when` by the exact path (A12 watched): a rise after A12_DOTS low
 * given. */
void nes_ppu_a12_drive(NesPpu *p, bool high, EmuTime when);
/* The latch's bits `bits` refreshed from `value` (open bus). */
void nes_ppu_refresh(NesPpu *p, uint8_t value, uint8_t bits);
/* OAM's corruption, rendering on again: row corrupt_row from row 0 (and the secondary OAM's
 * byte). */
void nes_ppu_corrupt_oam(NesPpu *p);
/* Registers as both paths write them: PPUCTRL (NMI's edge, the fetches' tables), OAMDATA,
 * PPUSCROLL. */
void nes_ppu_write_ctrl(NesPpu *p, uint8_t value, EmuTime now);
void nes_ppu_write_oam(NesPpu *p, uint8_t value);
void nes_ppu_write_scroll(NesPpu *p, uint8_t value);
/* The line's start kept (the fast path at its dot 0), for a replay. */
void nes_ppu_line_snapshot(NesPpu *p);

/* The exact path (nes_ppu_exact.c). */
/* From the line's start again up to `now` by the dot, its accesses replayed; by the dot
 * from then on. */
void    nes_ppu_exact_begin(NesPpu *p, EmuTime now);
/* Dots up to `now` (the exact path's halves). */
void    nes_ppu_exact_run(NesPpu *p, EmuTime now);
/* A register read or written at `now` as the chip sequences it; the read's value given the
 * fast path's `value` (2002h's). */
uint8_t nes_ppu_exact_read(NesPpu *p, unsigned reg, uint8_t value, EmuTime now);
void    nes_ppu_exact_write(NesPpu *p, unsigned reg, uint8_t value, EmuTime now);

#endif /* EMU_NES_NES_PPU_INTERNAL_H */
