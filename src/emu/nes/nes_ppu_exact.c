/*
 * emu/nes/nes_ppu_exact.c - The PPU's exact path (see nes_ppu.h): the chip by the half dot,
 * for the lines the fast path cannot take. The background's shift registers (their serial
 * inputs, their stale contents); the sprites' evaluation by the dot (OAMADDR's increments
 * from any address, the secondary OAM's address and its wrap, OAMDATA's byte on the bus),
 * their fetches into units with counters that run with rendering off; OAM's corruption when
 * rendering goes off within a line; the address bus whose low byte is the data's, with its
 * octal latch, and PPUDATA's accesses sequenced on it; PPUMASK's and PPUADDR's delays.
 *
 * The behavior is TriCNES's (the emulator of AccuracyCoin's author); its delays measured from
 * this machine's accesses (a write 1 tick before a dot starts) against AccuracyCoin: PPUMASK's
 * rendering bits the next dot, PPUADDR's v 4 dots on, PPUCTRL 2 ticks after the write,
 * PPUDATA's write 7; a read's byte, and PPUDATA's read begun, 9 ticks after the read.
 *
 * Ported from TriCNES (https://github.com/100thCoin/TriCNES), Copyright (c) 2025 Chris
 * Siebert, under the MIT License (its notice: THIRD-PARTY.md).
 */
#include "emu/nes/nes_ppu_internal.h"

#include <string.h>

/* What a dot's second half stores (NesPpuExact.commit). */
#define COMMIT_NT 0x01u
#define COMMIT_AT 0x02u
#define COMMIT_LO 0x04u
#define COMMIT_HI 0x08u

#define MASK_DELAY 1u    /* dots until PPUMASK's rendering bits (and the left columns') act */
#define ADDR_DELAY 4u    /* ... until PPUADDR's second write sets v */
#define OAM2_RESET 3u    /* half dots until the secondary OAM's address resets */
/* Quarters of a dot (master ticks NTSC) from the CPU's access: PPUCTRL taken; PPUDATA's
 * write begun; the read's end (its byte; PPUDATA's read begun). */
#define CTRL_LATE  2u
#define WRITE_LATE 7u
#define READ_END   9u

CORE_FORCE_INLINE EmuTime quarters(const NesPpu *p, unsigned n)
{
    return (EmuTime)n * p->div / 4u;
}

/* Rendering as PPUMASK has taken effect. */
CORE_FORCE_INLINE bool showing(const NesPpu *p)
{
    return (p->mask & NES_MASK_RENDER) != 0;
}

/* ---- The bus ------------------------------------------------------------------------ */

/* A read on the bus: the address its high byte and the octal latch; the byte then on the
 * low half (shared with the data). */
static uint8_t fetch(NesPpu *p)
{
    NesPpuExact *e = &p->ex;
    unsigned address = (e->bus & 0x3F00u) | e->octal;
    uint8_t value = nes_ppu_vram_read(p, address);
    e->bus = (uint16_t)((e->bus & 0xFF00u) | value);
    nes_ppu_latch_read(p, address);
    return value;
}

/* A sprite's pattern byte on the bus: from the sprites' own pages if they have them. */
static uint8_t fetch_sprite_pattern(NesPpu *p)
{
    NesPpuExact *e = &p->ex;
    unsigned address = (e->bus & 0x3F00u) | e->octal;
    uint8_t value = address < 0x2000u ? nes_ppu_sprite_read(p, address)
                                      : nes_ppu_vram_read(p, address);
    e->bus = (uint16_t)((e->bus & 0xFF00u) | value);
    nes_ppu_latch_read(p, address);
    return value;
}

/* v's vertical increment (PPUADDR's v just set: the old and new v ANDed, TriCNES's). */
static void inc_y(NesPpu *p)
{
    if (p->ex.copy_v) {
        p->v = (uint16_t)(p->ex.addr_v & p->ex.addr_t);
    } else {
        nes_ppu_inc_y(p);
    }
    p->v &= 0x7FFFu;
}

/* ---- PPUDATA's accesses ------------------------------------------------------------- */

static void port_idle(NesPpuDataPort *d)
{
    memset(d, 0, sizeof *d);
    d->chain[1] = d->chain[3] = true;
}

static bool port_busy(const NesPpuDataPort *d)
{
    return d->sr || d->go || d->chain[0] || d->chain[2] || d->chain[4] || !d->chain[1] ||
           !d->chain[3];
}

static void port_first(NesPpuDataPort *d)
{
    d->chain[0] = d->sr;
    d->chain[2] = !d->chain[1];
    d->chain[4] = !d->chain[3];
    d->ale = !d->chain[4] && d->chain[2];
}

static void port_second(NesPpuDataPort *d)
{
    d->chain[1] = !d->chain[0];
    d->chain[3] = !d->chain[2];
    if (!d->chain[3]) {
        d->sr = false;
    }
}

/* The port's first half: the bus latched for an access, a read's on the even dots of
 * rendering, the address latched on its odd ones. */
static void ports_first(NesPpu *p, unsigned dot, bool render_line)
{
    NesPpuExact *e = &p->ex;
    bool blank = !showing(p) || !render_line, even = ((dot - 1u) & 1u) != 0;
    e->blank = blank;
    e->palette_on = (e->bus & 0x3F00u) == 0x3F00u && blank;
    port_first(&e->data_read);
    e->data_read.go = e->data_read.chain[4] && !e->data_read.chain[2];
    e->read = e->data_read.go || (!blank && even);
    port_first(&e->data_write);
    e->step_latch = e->data_write.go;
    e->ale = e->data_read.ale || e->data_write.ale || (!blank && !even);
    if ((e->data_read.ale || e->data_write.ale) && !e->read) {
        e->bus = p->v;
        e->octal = (uint8_t)p->v;
    }
}

static void ports_end(NesPpu *p)
{
    NesPpuExact *e = &p->ex;
    if (e->data_read.go) {
        p->buffer = fetch(p);
        if (e->ale) {
            e->octal = (uint8_t)e->bus;
        }
    }
}

/* PPUDATA's write on the bus: the palette while not rendering, else the memory there. */
static void write_vram(NesPpu *p, uint8_t value)
{
    NesPpuExact *e = &p->ex;
    if (e->palette_on) {
        nes_ppu_palette_write(p, e->bus, value);
    } else {
        nes_ppu_vram_write(p, (uint16_t)((e->bus & 0x3F00u) | e->octal), value);
    }
}

static void ports_second(NesPpu *p)
{
    NesPpuExact *e = &p->ex;
    NesPpuDataPort *w = &e->data_write;
    e->step = e->step_latch || e->data_read.go;
    if (e->step) {
        if (!e->blank) {
            inc_y(p);   /* rendering: v's vertical increment */
        } else {
            p->v = (uint16_t)((p->v + ((p->ctrl & NES_CTRL_INC32) ? 32u : 1u)) & 0x7FFFu);
        }
    }
    e->ale = e->data_read.ale || w->ale;
    if (e->data_read.go) {
        p->buffer = fetch(p);
        if (e->ale) {
            e->octal = (uint8_t)e->bus;
        }
    }
    port_second(&e->data_read);
    port_second(w);
    w->go = w->chain[1] && !w->chain[3];
    if (w->go) {
        write_vram(p, e->write_data);
        if (e->ale) {
            e->octal = e->write_data;   /* the latch changed: written again */
            write_vram(p, e->write_data);
        }
    }
}

/* ---- The background ---------------------------------------------------------------- */

/* The pattern address register's low bits: the background's row, or the sprite's. */
static void check_par(NesPpu *p, unsigned dot)
{
    NesPpuExact *e = &p->ex;
    unsigned off = e->offset, flip = (e->attr & 0x80u) ? 8u : 0u, row;
    if (dot < 256u || dot > 320u) {
        e->par = (uint16_t)((e->par & 0x0FF8u) | ((p->ctrl & NES_CTRL_TILES) ? 0x1000u : 0u) |
                            ((p->v >> 12) & 7u));
        return;
    }
    row = flip ? 7u - (off & 7u) : off & 7u;
    if (!(p->ctrl & NES_CTRL_TALL)) {
        e->par = (uint16_t)((e->par & 0x0FF8u) | ((p->ctrl & NES_CTRL_SPRITES) ? 0x1000u : 0u) |
                            row);
    } else {
        e->par = (uint16_t)((e->par & 0x0FE8u) | ((e->pattern & 1u) ? 0x1000u : 0u) | row |
                            ((off & 8u) ^ flip) << 1);
    }
}

/* A tile's fetches by the dot: its address put out, its byte read the next dot. */
static void fetch_step(NesPpu *p, unsigned dot, unsigned step)
{
    NesPpuExact *e = &p->ex;
    uint16_t nt = (uint16_t)(0x2000u | (p->v & 0x0FFFu));
    if (e->ale && e->read) {
        e->octal = (uint8_t)e->bus;
    }
    switch (step) {
    case 0:
        e->bus = nt;
        break;
    case 1:
        e->bus = (uint16_t)((nt & 0xFF00u) | e->octal);
        e->fetched = fetch(p);
        e->commit |= COMMIT_NT;
        if (p->ex_ram != NULL) {
            p->ex_byte = p->ex_ram[p->v & 0x3FFu];
        }
        break;
    case 2:
        e->bus = (uint16_t)(0x23C0u | (p->v & 0x0C00u) | ((p->v >> 4) & 0x38u) |
                            ((p->v >> 2) & 0x07u));
        break;
    case 3:
        e->bus = (uint16_t)(0x2300u | (p->v & 0x0C00u) | e->octal);
        e->fetched = fetch(p);
        if (p->ex_ram != NULL) {   /* the MMC5 gives the byte: its palette in each quarter */
            e->fetched = (uint8_t)((p->ex_byte >> 6) * 0x55u);
            e->bus = (uint16_t)((e->bus & 0xFF00u) | e->fetched);
        }
        e->commit |= COMMIT_AT;
        break;
    case 4:
    case 6:
        check_par(p, dot);
        e->par = (uint16_t)(step == 4 ? e->par & ~8u : e->par | 8u);
        e->bus = e->par;
        break;
    default:   /* 5, 7: the pattern's bytes */
        e->bus = (uint16_t)((e->par & 0xFF00u) | e->octal);
        e->fetched = fetch(p);
        if (p->ex_ram != NULL) {   /* its 4 KB the extended attribute's */
            e->fetched = nes_ppu_ex_read(p, (e->bus & 0x3F00u) | e->octal);
            e->bus = (uint16_t)((e->bus & 0xFF00u) | e->fetched);
        }
        e->commit |= step == 5 ? COMMIT_LO : COMMIT_HI;
        break;
    }
    if (e->ale && !e->read) {
        e->octal = (uint8_t)e->bus;
    }
}

/* Dots 337-340 (two nametable reads no one uses) and 0. */
static void idle_fetch(NesPpu *p, unsigned line, unsigned dot)
{
    NesPpuExact *e = &p->ex;
    if (e->read) {
        e->octal = (uint8_t)e->bus;
    }
    if (dot == 0) {
        check_par(p, dot);
        e->par &= (uint16_t)~8u;
        if (line != nes_ppu_pre_line(p)) {
            e->bus = e->par;
        }
    } else if (dot <= 339u) {
        e->bus = (uint16_t)(0x2000u | (p->v & 0x0FFFu));
        if (dot == 338u) {
            e->fetched = fetch(p);
            e->commit |= COMMIT_NT;
        }
    } else {
        e->fetched = fetch(p);
    }
    if (e->ale && !e->read) {
        e->octal = (uint8_t)e->bus;
    }
}

/* The second half's stores: the tile's number into the pattern address register, its
 * attribute, its pattern's bytes; the second loads the shift registers, coarse X moves on. */
static void commit(NesPpu *p, unsigned dot)
{
    NesPpuExact *e = &p->ex;
    if (e->commit & COMMIT_NT) {
        unsigned tile = (dot < 256u || dot > 320u) ? (e->bus & 0xFFu) : e->pattern;
        e->par = (uint16_t)((e->par & 0x100Fu) | tile << 4);
        p->tile = (uint8_t)tile;
    }
    if (e->commit & COMMIT_AT) {
        unsigned a = e->fetched;
        if ((p->v & 3u) >= 2u) {
            a >>= 2;
        }
        if (((p->v >> 5) & 3u) >= 2u) {
            a >>= 4;
        }
        p->attr = (uint8_t)(a & 3u);
    }
    if (e->commit & COMMIT_LO) {
        p->pat_lo = e->fetched;
    }
    if (e->commit & COMMIT_HI) {
        e->pat_hi = e->fetched;
        e->bg_lo = (uint16_t)((e->bg_lo & 0xFF00u) | p->pat_lo);
        e->bg_hi = (uint16_t)((e->bg_hi & 0xFF00u) | e->pat_hi);
        e->at_latch = p->attr;
        nes_ppu_inc_x(p);
    }
    e->commit = 0;
}

/* The shift registers move on: 0s into the low plane, 1s into the high (serial in). */
static void shift_bg(NesPpuExact *e)
{
    e->bg_lo = (uint16_t)(e->bg_lo << 1);
    e->bg_hi = (uint16_t)(e->bg_hi << 1 | 1u);
    e->at_lo = (uint8_t)(e->at_lo << 1 | (e->at_latch & 1u));
    e->at_hi = (uint8_t)(e->at_hi << 1 | ((e->at_latch >> 1) & 1u));
}

/* ---- Sprites ------------------------------------------------------------------------- */

static void inc_oam2(NesPpu *p)
{
    if (!p->oam2_full && ++p->oam2_addr == 0x20u) {
        p->oam2_full = true;
        p->oam2_addr = 0;
    }
}

/* Rendering went off: the corruption pending, its row the secondary address's. */
static void corrupt_later(NesPpu *p)
{
    p->corrupt_off = false;
    p->ex.off_now = false;
    p->corrupt = true;
    p->corrupt_row = p->oam2_addr;
}

/* Dots 0-64: the secondary OAM cleared to FFh (the pre-render line reads it). */
static void clear_oam2(NesPpu *p, unsigned dot, bool shown, bool pre)
{
    NesPpuExact *e = &p->ex;
    if (dot & 1u) {
        if (!shown) {
            return;
        }
        e->oam_in = pre ? p->sec[p->oam2_addr & 0x1Fu] : 0xFFu;
        if (dot == 1u) {
            p->oam2_addr = 0;
            e->tick = 0;
            e->wrapped = false;
        }
        if (p->corrupt_off || e->off_now) {
            corrupt_later(p);
        }
        return;
    }
    if (dot == 0) {
        if (shown) {
            inc_oam2(p);
        }
        return;
    }
    if (!shown) {
        if (p->corrupt_off || e->off_now) {
            corrupt_later(p);
        }
        return;
    }
    if (!pre) {
        p->sec[p->oam2_addr & 0x1Fu] = e->oam_buffer;
    }
    if (p->corrupt_off) {
        corrupt_later(p);
    }
    inc_oam2(p);
    if (e->off_now && dot == 64u) {
        p->corrupt_off = false;
        e->off_now = false;
        p->corrupt = true;
    }
}

/* An even dot of the evaluation, OAMADDR not wrapped: the byte read written to the secondary
 * OAM (until it is full), OAMADDR and the secondary address moved on as the chip does. */
static void evaluate_even(NesPpu *p, unsigned dot, bool pre)
{
    NesPpuExact *e = &p->ex;
    unsigned h = nes_ppu_sprite_height(p);
    uint8_t before = p->oam_addr, sec_read;
    bool moves = !e->odd_off && !pre;
    if (!p->oam2_full && !pre) {
        p->sec[p->oam2_addr & 0x1Fu] = e->oam_buffer;
    }
    sec_read = p->sec[p->oam2_addr & 0x1Fu];
    if (e->tick == 0) {
        e->offset = (uint16_t)((p->line & 0xFFu) - e->oam_buffer);
        if (!e->nine && !pre && e->offset < h) {
            if (!p->oam2_full) {
                if (!e->odd_off) {
                    p->oam_addr++;
                    inc_oam2(p);
                }
                if (dot == 66u) {
                    p->zero_next = true;
                }
            } else {
                e->nine = true;
                p->status |= NES_STATUS_OVERFLOW;
                p->oam_addr++;
            }
            e->tick++;
        } else {
            if (dot == 66u) {
                p->zero_next = false;
            }
            if (moves) {
                if (p->oam2_full && !e->nine) {
                    p->oam_addr = (uint8_t)(p->oam_addr + ((p->oam_addr & 3u) == 3u ? 1u : 5u));
                } else {
                    p->oam_addr = (uint8_t)((p->oam_addr + 4u) & 0xFCu);
                }
            }
        }
    } else {
        if (e->tick == 3) {
            int row = (int)p->line - (int)e->oam_buffer;
            if (row >= 0 && row < (int)h) {
                if (moves) {
                    p->oam_addr = (uint8_t)(p->oam_addr + (p->oam2_full ? 4u : 1u));
                }
            } else if (moves || p->oam2_full) {
                p->oam_addr = (uint8_t)((p->oam_addr + 1u) & 0xFCu);
            }
        } else if (moves) {
            p->oam_addr++;
        }
        e->tick = (uint8_t)((e->tick + 1u) & 3u);
        if (!p->oam2_full && !pre) {
            inc_oam2(p);
        }
    }
    e->odd_off = false;
    if (p->oam_addr < before && p->oam_addr < 4u) {
        e->wrapped = true;
    }
    e->oam_in = sec_read;
}

/* Dots 65-256: the evaluation, a byte of OAM read on odd dots, used on even ones. */
static void evaluate(NesPpu *p, unsigned dot, bool shown, bool pre)
{
    NesPpuExact *e = &p->ex;
    if (dot == 65u && shown) {
        e->nine = false;
        e->odd_off = false;
        e->wrapped = false;
    }
    if (!showing(p) && !e->off_now) {
        return;
    }
    if (dot & 1u) {
        e->oam_in = p->oam[p->oam_addr];
        if (e->off_now) {
            p->corrupt_off = false;
            if (!pre) {
                p->oam_addr++;
            }
            e->odd_off = true;
        }
        return;
    }
    if (!e->wrapped) {
        evaluate_even(p, dot, pre);
    } else {
        if (!e->odd_off && !pre) {
            p->oam_addr = (uint8_t)((p->oam_addr + 4u) & 0xFCu);
        }
        e->oam_in = p->sec[p->oam2_addr & 0x1Fu];
    }
    if (e->off_now) {
        /* rendering just went off: the secondary address to the next sprite, the row */
        p->corrupt_off = false;
        e->off_now = false;
        p->corrupt = true;
        if ((p->oam2_addr & 3u) != 0 && !e->wrapped && !pre) {
            p->oam2_addr = (uint8_t)(((p->oam2_addr & 0xFCu) + 4u) & 0x1Fu);
        }
        p->corrupt_row = dot == 256u ? (e->odd_off ? 0u : 1u) : p->oam2_addr;
    }
    e->off_now = false;
}

/* A sprite's pattern byte as its unit takes it: mirrored, none if out of range. */
static uint8_t sprite_plane(NesPpu *p, uint8_t bits)
{
    NesPpuExact *e = &p->ex;
    if (e->attr & 0x40u) {
        bits = nes_ppu_flip(bits);
    }
    return e->offset < nes_ppu_sprite_height(p) ? bits : 0u;
}

/* Dots 257-320: secondary OAM's sprites fetched into the units, 8 dots each (Y, the tile and
 * the attributes read with two nametable reads no one uses; X four times; the pattern). */
static void fetch_sprites(NesPpu *p, unsigned dot, bool shown)
{
    NesPpuExact *e = &p->ex;
    NesPpuSprite *u = &p->unit[((dot - 1u) & 0x38u) >> 3];
    p->zero_cur = p->zero_next;
    if (shown) {
        p->oam_addr = 0;
    }
    if (p->corrupt_off) {
        corrupt_later(p);
    }
    if (e->read) {
        e->octal = (uint8_t)e->bus;
    }
    e->oam_in = shown ? p->sec[p->oam2_addr & 0x1Fu] : p->oam[p->oam_addr];
    if (shown) {
        switch ((dot - 1u) & 7u) {
        case 0:
            e->bus = (uint16_t)(0x2000u | (p->v & 0x0FFFu));
            inc_oam2(p);
            break;
        case 1:
            e->offset = (uint16_t)((p->line & 0xFFu) - e->oam_buffer);
            fetch_step(p, dot, 1);
            inc_oam2(p);
            break;
        case 2:
            e->pattern = e->oam_buffer;
            e->bus = (uint16_t)(0x2000u | (p->v & 0x0FFFu));
            inc_oam2(p);
            break;
        case 3:
            u->attr = e->attr = e->oam_buffer;
            fetch_step(p, dot, 1);
            break;
        case 4:
            u->counter = e->oam_buffer;
            check_par(p, dot);
            e->par &= (uint16_t)~8u;
            e->bus = e->par;
            break;
        case 5:
            check_par(p, dot);
            e->par &= (uint16_t)~8u;
            e->bus = (uint16_t)((e->par & 0xFF00u) | e->octal);
            u->lo = sprite_plane(p, fetch_sprite_pattern(p));
            break;
        case 6:
            check_par(p, dot);
            e->par |= 8u;
            e->bus = e->par;
            break;
        default:
            check_par(p, dot);
            e->par |= 8u;
            e->bus = (uint16_t)((e->par & 0xFF00u) | e->octal);
            u->hi = sprite_plane(p, fetch_sprite_pattern(p));
            inc_oam2(p);
            break;
        }
    }
    if (e->ale && !e->read) {
        e->octal = (uint8_t)e->bus;
    }
}

/* A rendering line's sprite work for the dot (the pre-render line's only reads). */
static void sprites(NesPpu *p, unsigned line, unsigned dot)
{
    NesPpuExact *e = &p->ex;
    bool shown = e->shown, pre = line == nes_ppu_pre_line(p);
    unsigned i;
    if (showing(p) && p->corrupt) {
        nes_ppu_corrupt_oam(p);
    }
    if (dot <= 64u) {
        clear_oam2(p, dot, shown, pre);
    } else if (dot <= 256u) {
        evaluate(p, dot, shown, pre);
    } else if (dot <= 320u) {
        fetch_sprites(p, dot, shown);
    } else {
        if (p->corrupt_off || e->off_now) {
            corrupt_later(p);
        }
        e->oam_in = showing(p) ? p->sec[p->oam2_addr & 0x1Fu] : p->oam[p->oam_addr];
        if (dot == 339u && !showing(p)) {
            for (i = 0; i < 8; i++) {
                p->unit[i].counter = 0;   /* drawn at once when rendering is on again */
            }
        }
    }
    if (shown && (dot == 63u || dot == 255u || dot == 339u)) {
        e->oam2_reset = OAM2_RESET;
    }
}

/* The units' counters run down to their X; then they shift out their pixels (while
 * rendering: off, they hold them). */
static void shift_units(NesPpu *p)
{
    unsigned i;
    for (i = 0; i < 8; i++) {
        NesPpuSprite *u = &p->unit[i];
        if (u->counter > 0 && !p->ex.skipped) {
            u->counter--;
        } else if (showing(p)) {
            u->lo = (uint8_t)(u->lo << 1);
            u->hi = (uint8_t)(u->hi << 1);
        }
    }
}

/* ---- Pixels -------------------------------------------------------------------------- */

static void pixel(NesPpu *p, unsigned line, unsigned dot)
{
    NesPpuExact *e = &p->ex;
    unsigned m = p->mask, fx = 15u - p->x, color = 0, pal = 0, scol = 0, spal = 0, i;
    bool front = false;
    if (!(m & NES_MASK_RENDER)) {
        p->picture[line][dot - 1u] = nes_ppu_blank_color(p);
        return;
    }
    if ((m & NES_MASK_TILES) && (dot > 8u || (m & NES_MASK_TILES_LEFT))) {
        color = ((e->bg_hi >> fx) & 1u) << 1 | ((e->bg_lo >> fx) & 1u);
        if (color != 0) {
            pal = ((e->at_hi >> (fx - 8u)) & 1u) << 1 | ((e->at_lo >> (fx - 8u)) & 1u);
        }
    }
    if ((m & NES_MASK_SPRITES) && (dot > 8u || (m & NES_MASK_SPRITES_LEFT))) {
        for (i = 0; i < 8; i++) {
            const NesPpuSprite *u = &p->unit[i];
            if (u->counter != 0 && !e->skipped) {
                continue;
            }
            scol = (unsigned)(u->hi >> 7) << 1 | (unsigned)(u->lo >> 7);
            spal = (u->attr & 3u) | 4u;
            front = !(u->attr & 0x20u);
            if (scol != 0) {
                break;
            }
        }
        if (i == 0 && p->zero_cur && (m & NES_MASK_TILES) && color != 0 && dot < 256u) {
            p->status |= NES_STATUS_HIT;
        }
        if (scol != 0 && (color == 0 || front)) {
            color = scol;
            pal = spal;
        }
    }
    p->picture[line][dot - 1u] = p->colors[pal << 2 | color];
}

/* ---- The dot -------------------------------------------------------------------------- */

/* A dot's first half (TriCNES's dot: the scroll's increments of the dot before, PPUMASK
 * and PPUADDR as they take effect, the sprites', the fetches, the pixel). */
static void first_half(NesPpu *p, unsigned line, unsigned dot)
{
    NesPpuExact *e = &p->ex;
    bool render_line = nes_ppu_render_line(p, line), pre = line == nes_ppu_pre_line(p);
    if (render_line && dot > 0 && showing(p) && e->renders >= 1u) {
        if (dot - 1u == 256u) {
            inc_y(p);
        } else if (dot - 1u == SPRITES_DOT) {
            p->v = (uint16_t)((p->v & ~V_HORI) | (p->t & V_HORI));
        }
        if (pre && dot > VERT_FROM && dot <= VERT_TO) {
            p->v = (uint16_t)((p->v & ~V_VERT) | (p->t & V_VERT));
        }
    }
    if (dot == 1u && line == p->line) {
        nes_ppu_line_flags(p, dot, dot + 1u);   /* the vertical blank's, the clearing */
    }
    nes_ppu_oam_refresh(p, line, dot, dot + 1u);
    if (line == 0 && dot == 2u) {
        e->skipped = false;
    }
    e->shown = showing(p);
    ports_first(p, dot, render_line);
    e->oam_latch = e->oam_buffer;
    e->copy_v = false;
    if (e->addr_delay != 0 && --e->addr_delay == 0) {
        e->copy_v = true;
        p->v = p->t;
        e->bus = p->v;
    }
    if (e->oam2_reset != 0) {
        e->oam2_reset--;
    }
    if (render_line) {
        sprites(p, line, dot);
    }
    if (!showing(p)) {
        e->renders = 0;
        e->bus = p->v;   /* not rendering: v on the bus */
    } else if (e->renders < 5u) {
        e->renders++;
    }
    if (e->mask_delay != 0 && --e->mask_delay == 0) {
        p->mask = (uint8_t)((p->mask & ~0x1Eu) | (e->mask_next & 0x1Eu));
    }
    if (e->off_delay != 0 && --e->off_delay == 0 && e->was_on &&
        !(e->mask_next & NES_MASK_RENDER) && render_line && !p->corrupt) {
        p->corrupt_off = true;
    }
    if (render_line || (line == VISIBLE_LINES && dot == 0)) {
        if (e->shown && ((dot >= 1u && dot <= 256u) || (dot >= NEXT_TILES && dot <= 336u))) {
            fetch_step(p, dot, (dot + 7u) & 7u);
        } else if (e->shown && (dot >= 337u || dot == 0)) {
            idle_fetch(p, line, dot);
        }
        if (dot >= 1u && dot <= 256u) {
            if (line < VISIBLE_LINES) {
                pixel(p, line, dot);
            }
            shift_units(p);
        }
    }
    ports_end(p);
}

static void second_half(NesPpu *p, unsigned line, unsigned dot)
{
    NesPpuExact *e = &p->ex;
    if (nes_ppu_render_line(p, line) && showing(p) &&
        ((dot >= 1u && dot <= SPRITES_DOT) || (dot >= NEXT_TILES && dot <= 336u))) {
        shift_bg(e);
    }
    if (e->oam2_reset != 0 && --e->oam2_reset == 0) {
        p->oam2_addr = 0;
        p->oam2_full = false;
    }
    commit(p, dot);
    if (e->shown || showing(p)) {
        e->oam_buffer = e->oam_in;
    }
    ports_second(p);
}

/* ---- Between the paths ------------------------------------------------------------------ */

void nes_ppu_line_snapshot(NesPpu *p)
{
    NesPpuLineStart *s = &p->start;
    s->valid = true;
    s->ctrl = p->ctrl;
    s->mask = p->mask;
    s->status = p->status;
    s->oam_addr = p->oam_addr;
    s->x = p->x;
    s->buffer = p->buffer;
    s->tile = p->tile;
    s->attr = p->attr;
    s->pat_lo = p->pat_lo;
    s->v = p->v;
    s->t = p->t;
    s->w = p->w;
    memcpy(s->bg, p->bg, sizeof s->bg);
    memcpy(s->sec, p->sec, sizeof s->sec);
    memcpy(s->unit, p->unit, sizeof s->unit);
    s->oam2_addr = p->oam2_addr;
    s->oam2_full = p->oam2_full;
    s->zero_next = p->zero_next;
    s->zero_cur = p->zero_cur;
    s->a12 = p->a12;
    /* (void *): arrays of pointers to const, which MSVC takes for const (C4090) */
    memcpy((void *)s->chr, p->chr, sizeof s->chr);
    memcpy(s->chr_write, p->chr_write, sizeof s->chr_write);
    memcpy((void *)s->nt, p->nt, sizeof s->nt);
    memcpy(s->nt_write, p->nt_write, sizeof s->nt_write);
    memcpy((void *)s->latch_page, p->latch_page, sizeof s->latch_page);
    memcpy(s->chr_latch, p->chr_latch, sizeof s->chr_latch);
    s->latch_rows = p->latch_rows;
    s->latched = p->latched;
    memcpy((void *)s->spr_chr, p->spr_chr, sizeof s->spr_chr);
    s->spr_split = p->spr_split;
    s->ex_ram = p->ex_ram;
    s->ex_chr = p->ex_chr;
    s->ex_byte = p->ex_byte;
}

/* The line back at its start. */
static void restore(NesPpu *p)
{
    const NesPpuLineStart *s = &p->start;
    p->ctrl = s->ctrl;
    p->mask = s->mask;
    p->status = s->status;
    p->oam_addr = s->oam_addr;
    p->x = s->x;
    p->buffer = s->buffer;
    p->tile = s->tile;
    p->attr = s->attr;
    p->pat_lo = s->pat_lo;
    p->v = s->v;
    p->t = s->t;
    p->w = s->w;
    memcpy(p->bg, s->bg, sizeof s->bg);
    memcpy(p->sec, s->sec, sizeof s->sec);
    memcpy(p->unit, s->unit, sizeof s->unit);
    p->oam2_addr = s->oam2_addr;
    p->oam2_full = s->oam2_full;
    p->zero_next = s->zero_next;
    p->zero_cur = s->zero_cur;
    p->a12 = s->a12;
    memcpy((void *)p->chr, s->chr, sizeof p->chr);
    memcpy(p->chr_write, s->chr_write, sizeof p->chr_write);
    memcpy((void *)p->nt, s->nt, sizeof p->nt);
    memcpy(p->nt_write, s->nt_write, sizeof p->nt_write);
    memcpy((void *)p->latch_page, s->latch_page, sizeof p->latch_page);
    memcpy(p->chr_latch, s->chr_latch, sizeof p->chr_latch);
    p->latch_rows = s->latch_rows;
    p->latched = s->latched;
    memcpy((void *)p->spr_chr, s->spr_chr, sizeof p->spr_chr);
    p->spr_split = s->spr_split;
    p->ex_ram = s->ex_ram;
    p->ex_chr = s->ex_chr;
    p->ex_byte = s->ex_byte;
    nes_ppu_update_colors(p);
    p->time -= (EmuTime)p->dot * p->div;
    p->dot = 0;
    p->skip = false;
    p->overflow_dot = 0;
}

/* The fast path's line start as the chip's: the two tiles' pixels into the shift registers
 * (an attribute each for the first 8, the latch's for the others). */
static void to_exact(NesPpu *p)
{
    NesPpuExact *e = &p->ex;
    unsigned i;
    memset(e, 0, sizeof *e);
    for (i = 0; i < 16u; i++) {
        unsigned px = p->bg[i];
        e->bg_lo = (uint16_t)(e->bg_lo | (px & 1u) << (15u - i));
        e->bg_hi = (uint16_t)(e->bg_hi | ((px >> 1) & 1u) << (15u - i));
        if (i < 8u) {
            e->at_lo = (uint8_t)(e->at_lo | ((px >> 2) & 1u) << (7u - i));
            e->at_hi = (uint8_t)(e->at_hi | ((px >> 3) & 1u) << (7u - i));
        }
    }
    e->at_latch = (uint8_t)((p->bg[8] >> 2) & 3u);
    e->shown = showing(p);
    e->bus = e->shown ? (uint16_t)(0x2000u | (p->v & 0x0FFFu)) : p->v;
    e->octal = (uint8_t)e->bus;
    e->par = (uint16_t)((p->ctrl & NES_CTRL_TILES) << 8 | (unsigned)p->tile << 4 | p->v >> 12);
    e->renders = e->shown ? 5u : 0u;
    e->was_on = e->shown;
    e->oam_in = e->oam_buffer = e->oam_latch =
        e->shown ? p->sec[p->oam2_addr & 0x1Fu] : p->oam[p->oam_addr];
    port_idle(&e->data_read);
    port_idle(&e->data_write);
    e->blank = !e->shown || !nes_ppu_render_line(p, p->line);
    p->exact = true;
}

/* The chip's line start as the fast path's (a line that ends as the fast path would end it):
 * the shift registers' 16 pixels, the units' pixels. */
static void to_fast(NesPpu *p)
{
    NesPpuExact *e = &p->ex;
    unsigned i;
    for (i = 0; i < 16u; i++) {
        unsigned b = 15u - i, attr = e->at_latch;
        if (i < 8u) {
            attr = ((e->at_hi >> (7u - i)) & 1u) << 1 | ((e->at_lo >> (7u - i)) & 1u);
        }
        p->bg[i] = (uint8_t)(((e->bg_lo >> b) & 1u) | ((e->bg_hi >> b) & 1u) << 1 | attr << 2);
    }
    nes_ppu_unit_pixels(p, p->spr_cur);
    p->exact = false;
    p->a12_next = 0;
    p->a12_dirty = true;
}

/* A line done by the dot: the fast path takes the next one if nothing is left that only the
 * chip's state holds (and the line was not one the fast path could not take). */
static void line_done(NesPpu *p)
{
    NesPpuExact *e = &p->ex;
    bool regular = !e->held && p->line != 0 && !e->skipped && e->mask_delay == 0 &&
                   e->off_delay == 0 && e->addr_delay == 0 && !e->off_now && !p->corrupt_off &&
                   e->oam2_reset == 0 && !port_busy(&e->data_read) &&
                   !port_busy(&e->data_write);
    e->held = false;
    if (regular) {
        to_fast(p);
    }
}

/* The dot's second half done: the next dot (the pre-render line's last skipped on odd frames
 * while rendering: line 0's dot 0 does its work). */
static void advance(NesPpu *p)
{
    p->dot++;
    p->time += p->div;
    if (p->line == nes_ppu_pre_line(p) && p->chip->odd_skip && p->dot == LAST_DOT) {
        p->skip = p->odd && showing(p);
        if (p->skip) {
            nes_ppu_next_line(p);
            p->ex.skipped = true;
            line_done(p);
            return;
        }
    }
    if (p->dot == NES_DOTS) {
        nes_ppu_next_line(p);
        line_done(p);
    }
}

void nes_ppu_exact_run(NesPpu *p, EmuTime now)
{
    NesPpuExact *e = &p->ex;
    while (p->exact) {
        bool skipped = p->line == 0 && p->dot == 0 && e->skipped;
        unsigned line = skipped ? nes_ppu_pre_line(p) : p->line;
        unsigned dot = skipped ? LAST_DOT : p->dot;
        if (!e->half) {
            if (p->time >= now) {
                return;
            }
            first_half(p, line, dot);
            if (p->a12_rise != NULL) {
                nes_ppu_a12_drive(p, (e->bus & 0x1000u) != 0, p->time);
            }
            e->half = true;
        }
        if (p->time + p->div / 2u >= now) {
            return;
        }
        second_half(p, line, dot);
        e->half = false;
        advance(p);
    }
}

/* An access of the line kept by the fast path, again by the dot. */
static void replay(NesPpu *p, const NesPpuAccess *a)
{
    switch (a->kind) {
    case ACCESS_WRITE:
        nes_ppu_exact_write(p, a->reg, a->value, a->time);
        break;
    case ACCESS_READ:
        if (a->reg == 2) {
            p->status &= (uint8_t)~NES_STATUS_VBLANK;
            p->w = false;
        } else {
            nes_ppu_exact_read(p, a->reg, 0, a->time);
        }
        break;
    case ACCESS_CHR:
        p->chr[a->reg] = a->read;
        p->chr_write[a->reg] = a->write;
        break;
    case ACCESS_SPR_CHR:
        p->spr_chr[a->reg] = a->read;
        p->spr_split = a->value != 0;
        break;
    case ACCESS_EX:
        if (a->reg == 0) {
            p->ex_ram = a->read;
        } else {
            p->ex_chr = a->read;
        }
        break;
    case ACCESS_LATCH:
        p->latch_page[a->reg >> 1][a->reg & 1u] = a->read;
        p->latch_rows = a->value & 3u;
        p->latched = (a->value & 4u) != 0;
        break;
    default:
        p->nt[a->reg] = a->read;
        p->nt_write[a->reg] = a->write;
        break;
    }
}

void nes_ppu_exact_begin(NesPpu *p, EmuTime now)
{
    unsigned i, count = p->access_count;
    if (p->exact) {
        return;
    }
    if (!p->start.valid && p->dot == 0) {
        nes_ppu_line_snapshot(p);
    }
    if (p->start.valid) {
        restore(p);
        to_exact(p);
        p->replayed = now;
        for (i = 0; i < count; i++) {
            nes_ppu_exact_run(p, p->accesses[i].time);
            replay(p, &p->accesses[i]);
        }
    } else {
        to_exact(p);   /* not a line the fast path ran from its start: as it is */
    }
    p->access_count = 0;
    p->ex.held = true;
    nes_ppu_exact_run(p, now);
    p->a12_next = 0;
    p->a12_dirty = true;
}

/* ---- Registers -------------------------------------------------------------------------- */

static void write_mask(NesPpu *p, uint8_t value)
{
    NesPpuExact *e = &p->ex;
    bool on = showing(p);
    e->mask_next = value;
    e->mask_delay = MASK_DELAY;
    e->off_delay = MASK_DELAY;
    e->was_on = on;
    if (nes_ppu_render_line(p, p->line) || p->line == VISIBLE_LINES) {
        if (on && !(value & NES_MASK_RENDER)) {
            e->off_now = true;
        } else if (!on && (value & NES_MASK_RENDER)) {
            p->corrupt = false;   /* on again out of the vertical blank: no corruption */
        }
    }
    p->mask = (uint8_t)((p->mask & 0x1Eu) | (value & 0xE1u));   /* greyscale, emphasis now */
    nes_ppu_update_colors(p);
    p->a12_dirty = true;
}

void nes_ppu_exact_write(NesPpu *p, unsigned reg, uint8_t value, EmuTime now)
{
    NesPpuExact *e = &p->ex;
    e->held = true;
    switch (reg) {
    case 0:
        p->t = (uint16_t)((p->t & ~(V_NT_X | V_NT_Y)) | (value & NES_CTRL_NAMETABLE) << 10);
        nes_ppu_exact_run(p, now + quarters(p, CTRL_LATE));
        nes_ppu_write_ctrl(p, value, now);
        break;
    case 1:
        write_mask(p, value);
        break;
    case 3:
        p->oam_addr = value;
        break;
    case 4:
        nes_ppu_write_oam(p, value);
        break;
    case 5:
        nes_ppu_write_scroll(p, value);
        break;
    case 6:
        if (!p->w) {
            p->t = (uint16_t)((p->t & 0x00FFu) | (value & 0x3Fu) << 8);
        } else {
            p->t = (uint16_t)((p->t & 0xFF00u) | value);
            e->addr_delay = ADDR_DELAY;
            e->addr_t = p->t;
            e->addr_v = p->v;
        }
        p->w = !p->w;
        break;
    case 7:
        e->write_data = value;
        nes_ppu_exact_run(p, now + quarters(p, WRITE_LATE));
        e->data_write.sr = true;
        break;
    default:
        break;
    }
}

uint8_t nes_ppu_exact_read(NesPpu *p, unsigned reg, uint8_t value, EmuTime now)
{
    NesPpuExact *e = &p->ex;
    bool live = now >= p->replayed;
    e->held = true;
    nes_ppu_exact_run(p, now + quarters(p, READ_END));
    if (reg == 4) {
        return showing(p) && p->line < VISIBLE_LINES ? e->oam_latch : p->oam[p->oam_addr];
    }
    if ((e->bus & 0x3F00u) == 0x3F00u) {
        value = (uint8_t)((p->palette[nes_ppu_palette_index(p->v)] &
                           ((p->mask & NES_MASK_GREY) ? 0x30u : 0x3Fu)) |
                          (nes_ppu_peek(p, 0) & 0xC0u));
        if (live) {
            nes_ppu_refresh(p, value, 0x3Fu);
        }
    } else {
        value = p->buffer;
        if (live) {
            nes_ppu_refresh(p, value, 0xFFu);
        }
    }
    e->data_read.sr = true;   /* PPUDATA's read begins as the CPU's ends */
    return value;
}
