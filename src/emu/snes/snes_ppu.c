/*
 * emu/snes/snes_ppu.c - The PPU's registers, memory and timing (see
 * snes_ppu.h); its pixels are snes_ppu_render.c's.
 *
 * The registers' quirks are bsnes's: the scroll registers' shared latch
 * (and Mode 7's), VRAM's read-ahead word and address remapping, OAM's
 * even byte latched until the odd one, CGRAM's low byte latched, the
 * latched counters read low then high, the two PPUs' open buses.
 */
#include "emu/snes/snes_ppu_internal.h"

#include "emu/snes/snes_machine.h"

#include <string.h>

#define PIXEL_H     56u     /* pixel 0's place in a line (master cycles); 4 a pixel */
#define CGRAM_SHUT  88u     /* CGRAM read by the chip from here to hblank (ares's) */
#define HBLANK_H    1096u
#define PPU1_VERSION 1u
#define PPU2_VERSION 3u

/* ---- Drawing ---------------------------------------------------------------------------- */

/* A line's start: its first hi-res left half the sub screen's pixel, without color math. */
static void start_line(SnesPpu *p)
{
    p->math.enable = false;
    p->math.clear = true;
}

/* The line's pixels drawn up to x (its end: the next line's start, the vertical mosaic's
 * next line). */
static void draw_to(SnesMachine *m, unsigned x)
{
    SnesPpu *p = &m->ppu;
    if (x > p->x) {
        snes_ppu_draw(m, p->line, p->x, x);
        p->x = x;
    }
    if (p->x == 256u) {
        if (p->mosaic_left <= 1u) {
            p->mosaic_line = p->line + 1u;
            p->mosaic_left = (unsigned)(p->mosaic >> 4) + 1u;
        } else {
            p->mosaic_left--;
        }
        p->line++;
        p->x = 0;
        start_line(p);
    }
}

void snes_ppu_catch_up(SnesMachine *m, EmuTime now)
{
    SnesPpu *p = &m->ppu;
    unsigned v, h, x;
    if (p->line >= m->vdisp) {
        return;
    }
    if (now < p->due) {   /* no pixel to draw yet: the same line */
        p->h = (unsigned)(now - p->line_time);
        return;
    }
    if (now >= snes_machine_frame_end(m)) {
        v = m->vdisp;
        h = 0;
    } else {
        snes_machine_position(m, now, &v, &h);
    }
    while (p->line < v && p->line < m->vdisp) {
        draw_to(m, 256);
    }
    if (p->line == v && v < m->vdisp) {
        x = h < PIXEL_H ? 0u : CORE_MIN((h - PIXEL_H) >> 2, 256u);
        draw_to(m, x);
    }
    p->h = h;
    p->line_time = now - h;
    p->due = 0;
    if (p->line == v) {
        p->due = p->line_time + PIXEL_H + 4u * (p->x + 1u);
    } else if (p->line == v + 1u) {   /* line v done: the next one's first pixel, at least */
        p->due = p->line_time + SNES_LINE - 4u + PIXEL_H + 4u;
    }
}

void snes_ppu_vblank(SnesMachine *m, EmuTime now)
{
    SnesPpu *p = &m->ppu;
    snes_ppu_catch_up(m, now);
    while (p->line < m->vdisp) {
        draw_to(m, 256);
    }
    p->pictures++;
    p->picture_at = now;
    p->picture_interlace = m->interlace;
    p->picture_lines = m->vdisp - 1u;
    if (!(p->inidisp & 0x80u)) {
        p->oam_reading = (uint8_t)snes_ppu_oam_reading(m, m->vdisp - 1u, ~0u);
        p->oam_address = (uint16_t)(p->oam_base << 1);
    }
}

void snes_ppu_frame(SnesMachine *m)
{
    SnesPpu *p = &m->ppu;
    p->line = 1;
    p->x = 0;
    p->due = 0;
    p->obj_dirty = true;   /* OAM may have been set directly (snes_machine_poke, tests) */
    start_line(p);
    p->obj_line = 0;
    p->mosaic_line = 1;
    p->mosaic_left = (unsigned)(p->mosaic >> 4) + 1u;
    p->range_over = p->time_over = false;
}

/* ---- Memory access ------------------------------------------------------------------ */

/* VRAM: in vblank or forced blank (the picture drawn to now first). */
static bool vram_open(const SnesMachine *m)
{
    return (m->ppu.inidisp & 0x80u) || m->ppu.line >= m->vdisp;
}

/* Where OAM's byte at address `a` (10 bits) is read or written at `now`: while the chip
 * draws (no forced blank, lines 0 to the picture's last) the entry of the sprite it is
 * reading (20 §4). */
static unsigned oam_place(SnesMachine *m, unsigned a, EmuTime now)
{
    unsigned v, h, sprite;
    if (!(m->ppu.inidisp & 0x80u)) {
        snes_machine_position(m, now, &v, &h);
        if (v < m->vdisp) {
            sprite = snes_ppu_oam_reading(m, v, h);
            return (a & 0x200u) ? 0x200u | sprite >> 2 : sprite << 2 | (a & 1u);
        }
    }
    return (a & 0x200u) ? 0x200u | (a & 0x1Fu) : a;
}

/* Where CGRAM's color is read or written at `now` (the picture drawn to now): while the
 * chip draws (no forced blank, lines 1 to the picture's last, H 88 to 1096) the color it
 * read last (20 §4). */
static uint8_t cgram_place(SnesMachine *m, EmuTime now)
{
    SnesPpu *p = &m->ppu;
    unsigned v, h;
    if (!(p->inidisp & 0x80u)) {
        snes_machine_position(m, now, &v, &h);
        if (v > 0 && v < m->vdisp && h >= CGRAM_SHUT && h < HBLANK_H) {
            return snes_ppu_cgram_reading(p, p->line == v ? p->x : 256u);
        }
    }
    return p->cg_address;
}

static unsigned vram_remap(const SnesPpu *p)
{
    unsigned a = p->vram_address;
    switch ((p->vmain >> 2) & 3u) {
    case 1: return (a & 0xFF00u) | (a & 0x001Fu) << 3 | ((a >> 5) & 7u);
    case 2: return (a & 0xFE00u) | (a & 0x003Fu) << 3 | ((a >> 6) & 7u);
    case 3: return (a & 0xFC00u) | (a & 0x007Fu) << 3 | ((a >> 7) & 7u);
    default: return a;
    }
}

static void vram_prefetch(SnesPpu *p)
{
    unsigned a = (vram_remap(p) & 0x7FFFu) << 1;
    p->vram_latch = (uint16_t)(p->vram[a] | p->vram[a + 1u] << 8);
}

static void vram_step(SnesPpu *p)
{
    static const uint8_t STEP[4] = { 1, 32, 128, 128 };
    p->vram_address = (uint16_t)(p->vram_address + STEP[p->vmain & 3u]);
}

/* OAMDATA: an even byte latched, written with the odd one; the high table's at once. */
static void oam_write(SnesMachine *m, uint8_t value, EmuTime now)
{
    SnesPpu *p = &m->ppu;
    unsigned a = p->oam_address;
    p->oam_address = (uint16_t)((a + 1u) & 0x3FFu);
    if (!(a & 1u)) {
        p->oam_latch = value;
    }
    if (a & 0x200u) {
        p->oam[oam_place(m, a, now)] = value;
    } else if (a & 1u) {
        p->oam[oam_place(m, a - 1u, now)] = p->oam_latch;
        p->oam[oam_place(m, a, now)] = value;
    } else {
        return;
    }
    p->obj_dirty = true;
}

/* ---- Registers ---------------------------------------------------------------------- */

/* The scroll registers: BGnHOFS (with Mode 7's for BG1), BGnVOFS. */
static void scroll_write(SnesPpu *p, unsigned reg, uint8_t value)
{
    unsigned bg = (reg - 0x0Du) >> 1;
    if (bg == 0) {
        int v = (int)((unsigned)value << 8 | p->m7_latch) & 0x1FFF;
        v = (v ^ 0x1000) - 0x1000;
        if (!(reg & 1u)) {
            p->m7vofs = (int16_t)v;
        } else {
            p->m7hofs = (int16_t)v;
        }
        p->m7_latch = value;
    }
    if (reg & 1u) {
        p->hofs[bg] = (uint16_t)(((unsigned)value << 8 | (p->bg_latch & ~7u) |
                                  (p->hofs_latch & 7u)) & 0x3FFu);
        p->hofs_latch = value;
    } else {
        p->vofs[bg] = (uint16_t)(((unsigned)value << 8 | p->bg_latch) & 0x3FFu);
    }
    p->bg_latch = value;
}

static int16_t m7_signed13(SnesPpu *p, uint8_t value)
{
    int v = (int)((unsigned)value << 8 | p->m7_latch) & 0x1FFF;
    p->m7_latch = value;
    return (int16_t)((v ^ 0x1000) - 0x1000);
}

static void ppu_write(SnesMachine *m, uint8_t reg, uint8_t value, EmuTime now)
{
    SnesPpu *p = &m->ppu;
    snes_ppu_catch_up(m, now);
    switch (reg) {
    case 0x00: p->inidisp = value; break;
    case 0x01: p->obsel = value; p->obj_dirty = true; break;
    case 0x02:
        p->oam_base = (uint16_t)((p->oam_base & 0x100u) | value);
        p->oam_address = (uint16_t)(p->oam_base << 1);
        break;
    case 0x03:
        p->oam_base = (uint16_t)((value & 1u) << 8 | (p->oam_base & 0xFFu));
        p->oam_priority = (value & 0x80u) != 0;
        p->oam_address = (uint16_t)(p->oam_base << 1);
        break;
    case 0x04: oam_write(m, value, now); break;
    case 0x05: p->bgmode = value; break;
    case 0x06:
        p->mosaic = value;
        p->mosaic_line = p->line;
        p->mosaic_left = (unsigned)(value >> 4) + 1u;
        break;
    case 0x07: case 0x08: case 0x09: case 0x0A: p->bgsc[reg - 0x07u] = value; break;
    case 0x0B: case 0x0C: p->bgnba[reg - 0x0Bu] = value; break;
    case 0x0D: case 0x0E: case 0x0F: case 0x10:
    case 0x11: case 0x12: case 0x13: case 0x14:
        scroll_write(p, reg, value);
        break;
    case 0x15: p->vmain = value; break;
    case 0x16:
        p->vram_address = (uint16_t)((p->vram_address & 0xFF00u) | value);
        vram_prefetch(p);
        break;
    case 0x17:
        p->vram_address = (uint16_t)((p->vram_address & 0x00FFu) | value << 8);
        vram_prefetch(p);
        break;
    case 0x18: case 0x19:
        if (vram_open(m)) {
            p->vram[((vram_remap(p) & 0x7FFFu) << 1) + (reg & 1u)] = value;
        }
        if ((unsigned)(reg & 1u) == (unsigned)(p->vmain >> 7)) {
            vram_step(p);
        }
        break;
    case 0x1A: p->m7sel = value; break;
    case 0x1B: case 0x1C: case 0x1D: case 0x1E:
        p->m7[reg - 0x1Bu] = (int16_t)((unsigned)value << 8 | p->m7_latch);
        p->m7_latch = value;
        break;
    case 0x1F: p->m7x = m7_signed13(p, value); break;
    case 0x20: p->m7y = m7_signed13(p, value); break;
    case 0x21: p->cg_address = value; p->cg_high = false; break;
    case 0x22:
        if (!p->cg_high) {
            p->cg_latch = value;
        } else {
            p->cgram[cgram_place(m, now)] = (uint16_t)((value & 0x7Fu) << 8 | p->cg_latch);
            p->cg_address++;
        }
        p->cg_high = !p->cg_high;
        break;
    case 0x23: case 0x24: case 0x25: p->wsel[reg - 0x23u] = value; break;
    case 0x26: case 0x27: case 0x28: case 0x29: p->wh[reg - 0x26u] = value; break;
    case 0x2A: case 0x2B: p->wlog[reg - 0x2Au] = value; break;
    case 0x2C: p->tm = value; break;
    case 0x2D: p->ts = value; break;
    case 0x2E: p->tmw = value; break;
    case 0x2F: p->tsw = value; break;
    case 0x30: p->cgwsel = value; break;
    case 0x31: p->cgadsub = value; break;
    case 0x32: {
        unsigned c = value & 31u;
        if (value & 0x20u) {
            p->fixed = (uint16_t)((p->fixed & ~0x001Fu) | c);
        }
        if (value & 0x40u) {
            p->fixed = (uint16_t)((p->fixed & ~0x03E0u) | c << 5);
        }
        if (value & 0x80u) {
            p->fixed = (uint16_t)((p->fixed & ~0x7C00u) | c << 10);
        }
        break;
    }
    case 0x33:
        p->setini = value;
        p->obj_dirty = true;
        snes_machine_set_vdisp(m, (value & 4u) ? 240u : 225u, now);
        break;
    default:
        break;
    }
}

static void ppu_bus_write(SnesMachine *m, uint8_t address, uint8_t value, EmuTime now)
{
    ppu_write(m, address, value, now);
}

void snes_ppu_latch_counters(SnesMachine *m, EmuTime now)
{
    SnesPpu *p = &m->ppu;
    unsigned v, h;
    snes_machine_position(m, now, &v, &h);
    p->hcounter = (uint16_t)(h >> 2);
    p->vcounter = (uint16_t)v;
    p->counters_latched = true;
}

/* 2134h-213Fh. */
static uint8_t ppu_read(SnesMachine *m, uint8_t reg, EmuTime now)
{
    SnesPpu *p = &m->ppu;
    uint8_t v;
    switch (reg) {
    case 0x34: case 0x35: case 0x36: {
        int32_t product = (int32_t)p->m7[0] * (int8_t)(p->m7[1] >> 8);
        v = (uint8_t)((uint32_t)product >> (8u * (reg - 0x34u)));
        p->ppu1_mdr = v;
        return v;
    }
    case 0x37:
        snes_ppu_latch_counters(m, now);
        return m->cpu.data;
    case 0x38: {
        unsigned a = p->oam_address;
        v = p->oam[oam_place(m, a, now)];
        p->oam_address = (uint16_t)((a + 1u) & 0x3FFu);
        p->ppu1_mdr = v;
        return v;
    }
    case 0x39: case 0x3A:
        v = (uint8_t)(reg == 0x39 ? p->vram_latch : p->vram_latch >> 8);
        if ((unsigned)(reg == 0x3A) == (unsigned)(p->vmain >> 7)) {
            vram_prefetch(p);
            vram_step(p);
        }
        p->ppu1_mdr = v;
        return v;
    case 0x3B: {
        uint16_t color;
        snes_ppu_catch_up(m, now);
        color = p->cgram[cgram_place(m, now)];
        if (!p->cg_high) {
            v = (uint8_t)color;
        } else {
            v = (uint8_t)((color >> 8) | (p->ppu2_mdr & 0x80u));
            p->cg_address++;
        }
        p->cg_high = !p->cg_high;
        p->ppu2_mdr = v;
        return v;
    }
    case 0x3C: case 0x3D: {
        bool *high = reg == 0x3C ? &p->hcounter_high : &p->vcounter_high;
        uint16_t counter = reg == 0x3C ? p->hcounter : p->vcounter;
        v = *high ? (uint8_t)(((counter >> 8) & 1u) | (p->ppu2_mdr & 0xFEu)) : (uint8_t)counter;
        *high = !*high;
        p->ppu2_mdr = v;
        return v;
    }
    case 0x3E:
        v = (uint8_t)((p->time_over ? 0x80u : 0u) | (p->range_over ? 0x40u : 0u) |
                      (p->ppu1_mdr & 0x10u) | PPU1_VERSION);
        p->ppu1_mdr = v;
        return v;
    case 0x3F:
        v = (uint8_t)((m->field ? 0x80u : 0u) | (p->counters_latched ? 0x40u : 0u) |
                      (p->ppu2_mdr & 0x20u) | (m->model->pal ? 0x10u : 0u) | PPU2_VERSION);
        p->counters_latched = false;
        p->hcounter_high = p->vcounter_high = false;
        p->ppu2_mdr = v;
        return v;
    default:
        return p->ppu1_mdr;
    }
}

static uint8_t ppu_bus_read(SnesMachine *m, uint8_t address, EmuTime now)
{
    return ppu_read(m, address, now);
}

/* The write-only registers that read as PPU1's open bus; the others as the CPU's. */
static uint8_t ppu1_open(SnesMachine *m, uint8_t address, EmuTime now)
{
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return m->ppu.ppu1_mdr;
}

void snes_ppu_attach(SnesMachine *m)
{
    static const uint8_t PPU1_OPEN[] = { 0x04, 0x05, 0x06, 0x08, 0x09, 0x0A, 0x14, 0x15, 0x16,
                                         0x18, 0x19, 0x1A, 0x24, 0x25, 0x26, 0x28, 0x29, 0x2A };
    unsigned i;
    for (i = 0; i <= 0x33u; i++) {
        m->bus_write[i] = ppu_bus_write;
    }
    for (i = 0x34; i <= 0x3Fu; i++) {
        m->bus_read[i] = ppu_bus_read;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(PPU1_OPEN); i++) {
        m->bus_read[PPU1_OPEN[i]] = ppu1_open;
    }
}

/* ---- Power --------------------------------------------------------------------------------- */

void snes_ppu_power_on(SnesMachine *m)
{
    SnesPpu *p = &m->ppu;
    memset(p, 0, offsetof(SnesPpu, picture));
    memset(p->picture, 0, sizeof p->picture);
    p->picture_lines = 224;
    snes_ppu_reset(m);
}

void snes_ppu_reset(SnesMachine *m)
{
    SnesPpu *p = &m->ppu;
    p->inidisp = 0x80;
    p->setini = 0;
    p->line = m->vdisp;   /* nothing drawn until the next frame */
    p->x = 0;
    p->due = 0;
}

/* ---- The picture ------------------------------------------------------------------------- */

unsigned snes_ppu_picture_height(const SnesPpu *p)
{
    return 2u * p->picture_lines;
}

void snes_ppu_picture_rgb(const SnesPpu *p, uint32_t *pixels, int stride)
{
    unsigned rows = snes_ppu_picture_height(p), y, x;
    for (y = 0; y < rows; y++) {
        const uint16_t *in = p->picture[p->picture_interlace ? y : y & ~1u];
        uint32_t *out = pixels + (size_t)y * (size_t)stride;
        for (x = 0; x < SNES_PICTURE_WIDTH; x++) {
            unsigned c = in[x];
            unsigned r = c & 31u, g = (c >> 5) & 31u, b = (c >> 10) & 31u;
            out[x] = (uint32_t)((r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 |
                                (b << 3 | b >> 2));
        }
    }
}
