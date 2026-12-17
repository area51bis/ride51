/*
 * emu/snes/snes_ppu_render.c - The PPU's pixels (see snes_ppu.h): a line's
 * pixels x0 to x1 drawn with the registers as they are.
 *
 * Each layer is drawn into its own row (a color and a priority a pixel,
 * the priority the mode's for the layer and the tile's bit: PRIORITY), its
 * mosaic applied, then put on the main and sub screens where it is above
 * what is there and not masked by its window. The sprites of a line are
 * drawn once, at its first pixel, from the line before's comparison.
 * Then each pixel: the main screen's forced to black and color math with
 * the sub screen or the fixed color, by the color window; brightness.
 * Hi-res modes (5, 6) draw the backgrounds 512 pixels wide, the odd ones
 * on the main screen and the even on the sub screen; the picture's two
 * halves of a pixel are then the main screen over the sub and the sub
 * over the main, as bsnes has them.
 */
#include "emu/snes/snes_ppu_internal.h"

#include "emu/snes/snes_machine.h"

#include <string.h>

#define WIDTH 256u
#define FETCH_H 1080u   /* the sprites' slivers fetched from here (master cycles into a line) */

/* Each mode's priorities, back to front from 1: [mode, or 8: mode 1 with BG3 high][layer:
 * BG1-BG4, OBJ][the tile's priority bit, or the sprite's 0-3]. 0: no such layer. */
static const uint8_t PRIORITY[9][5][4] = {
    { { 8, 11 }, { 7, 10 }, { 2, 5 }, { 1, 4 }, { 3, 6, 9, 12 } },
    { { 6, 9 }, { 5, 8 }, { 1, 3 }, { 0, 0 }, { 2, 4, 7, 10 } },
    { { 3, 7 }, { 1, 5 }, { 0, 0 }, { 0, 0 }, { 2, 4, 6, 8 } },
    { { 3, 7 }, { 1, 5 }, { 0, 0 }, { 0, 0 }, { 2, 4, 6, 8 } },
    { { 3, 7 }, { 1, 5 }, { 0, 0 }, { 0, 0 }, { 2, 4, 6, 8 } },
    { { 3, 7 }, { 1, 5 }, { 0, 0 }, { 0, 0 }, { 2, 4, 6, 8 } },
    { { 2, 5 }, { 0, 0 }, { 0, 0 }, { 0, 0 }, { 1, 3, 4, 6 } },
    { { 3, 3 }, { 1, 5 }, { 0, 0 }, { 0, 0 }, { 2, 4, 6, 7 } },
    { { 5, 8 }, { 4, 7 }, { 1, 10 }, { 0, 0 }, { 2, 3, 6, 9 } },
};

/* Bits a pixel of each background in each mode (0: none; mode 7 apart). */
static const uint8_t BPP[8][4] = {
    { 2, 2, 2, 2 }, { 4, 4, 2, 0 }, { 4, 4, 0, 0 }, { 8, 4, 0, 0 },
    { 8, 2, 0, 0 }, { 4, 2, 0, 0 }, { 4, 0, 0, 0 }, { 0, 0, 0, 0 },
};

/* The sprites' sizes by OBSEL: [size][small, large][width, height]. */
static const uint8_t OBJ_SIZE[8][2][2] = {
    { { 8, 8 }, { 16, 16 } },   { { 8, 8 }, { 32, 32 } },   { { 8, 8 }, { 64, 64 } },
    { { 16, 16 }, { 32, 32 } }, { { 16, 16 }, { 64, 64 } }, { { 32, 32 }, { 64, 64 } },
    { { 16, 32 }, { 32, 64 } }, { { 16, 32 }, { 32, 32 } },
};

/* A byte of a bit plane as 8 pixels, one byte each (the leftmost the lowest): EXPAND[b];
 * a byte's lowest set bit (of a byte not 0): LOWEST[b]. */
static uint64_t EXPAND[256];
static uint8_t  LOWEST[256];
static bool     expand_ready;

static void expand_init(void)
{
    unsigned b, i;
    for (b = 0; b < 256; b++) {
        uint64_t v = 0;
        for (i = 0; i < 8; i++) {
            v |= (uint64_t)((b >> (7u - i)) & 1u) << (8u * i);
        }
        EXPAND[b] = v;
        for (i = 0; i < 7u && !((b >> i) & 1u); i++) {
        }
        LOWEST[b] = (uint8_t)i;
    }
    expand_ready = true;
}

/* A layer's row: the color, its CGRAM index (SNES_DIRECT_COLOR: none) and the priority
 * (0: transparent) of each pixel; 512 for hi-res. */
typedef struct LayerRow {
    uint16_t color[2u * WIDTH];
    uint16_t index[2u * WIDTH];
    uint8_t  priority[2u * WIDTH];
} LayerRow;

static uint16_t vram_word(const SnesPpu *p, unsigned address)
{
    address = (address & 0x7FFFu) << 1;
    return (uint16_t)(p->vram[address] | p->vram[address + 1u] << 8);
}

/* A tile's row of `bpp` bits at word `address`: 8 pixels, a byte each. */
static uint64_t plane_pair(const SnesPpu *p, unsigned address, unsigned plane)
{
    uint16_t w = vram_word(p, address + plane * 4u);
    return EXPAND[w & 0xFFu] << plane | EXPAND[w >> 8] << (plane + 1u);
}

static uint64_t tile_row(const SnesPpu *p, unsigned address, unsigned bpp)
{
    uint64_t v = plane_pair(p, address, 0);
    if (bpp >= 4u) {
        v |= plane_pair(p, address, 2);
        if (bpp == 8u) {
            v |= plane_pair(p, address, 4) | plane_pair(p, address, 6);
        }
    }
    return v;
}

/* 8 bits of direct color and a tile's palette bits, as 15-bit BGR. */
static uint16_t direct_color(unsigned index, unsigned palette)
{
    return (uint16_t)((index & 7u) << 2 | (palette & 1u) << 1 | (index & 0x38u) << 4 |
                      (palette & 2u) << 5 | (index & 0xC0u) << 7 | (palette & 4u) << 10);
}

static unsigned mode_key(const SnesPpu *p)
{
    unsigned mode = p->bgmode & 7u;
    return mode == 1u && (p->bgmode & 8u) ? 8u : mode;
}

/* ---- Windows ------------------------------------------------------------------------- */

/* Whether `layer`'s window (BG1-4, OBJ, 5: color) covers pixel x. */
static bool window_at(const SnesPpu *p, unsigned layer, unsigned x)
{
    unsigned sel = (unsigned)(p->wsel[layer >> 1] >> ((layer & 1u) * 4u)) & 15u;
    unsigned logic = (unsigned)(p->wlog[layer >> 2] >> ((layer & 3u) * 2u)) & 3u;
    bool one = (sel & 2u) != 0, two = (sel & 8u) != 0, a, b;
    if (!one && !two) {
        return false;
    }
    a = (x >= p->wh[0] && x <= p->wh[1]) != ((sel & 1u) != 0);
    b = (x >= p->wh[2] && x <= p->wh[3]) != ((sel & 4u) != 0);
    if (!two) {
        return a;
    }
    if (!one) {
        return b;
    }
    switch (logic) {
    case 0: return a || b;
    case 1: return a && b;
    case 2: return a != b;
    default: return a == b;
    }
}

/* ---- Backgrounds ----------------------------------------------------------------------- */

/* A background's tile map entry at its pixel (h, v). */
/* A tile's row with its pixels in the other order (flipped horizontally). */
static uint64_t reverse(uint64_t v)
{
    v = (v & 0x00000000FFFFFFFFull) << 32 | v >> 32;
    v = (v & 0x0000FFFF0000FFFFull) << 16 | (v >> 16 & 0x0000FFFF0000FFFFull);
    return (v & 0x00FF00FF00FF00FFull) << 8 | (v >> 8 & 0x00FF00FF00FF00FFull);
}

/* The map's row for line v: its first entry's address. */
static unsigned map_row(const SnesPpu *p, unsigned bg, unsigned v, bool tall)
{
    unsigned sc = p->bgsc[bg], ty = v >> (tall ? 4u : 3u);
    unsigned address = (unsigned)(sc & 0xFCu) << 8 | (ty & 31u) << 5;
    if ((sc & 2u) && (ty & 32u)) {
        address += (sc & 1u) ? 0x800u : 0x400u;
    }
    return address;
}

/* The entry at h in the map's row `row`. */
static uint16_t row_entry(const SnesPpu *p, unsigned bg, unsigned row, unsigned h, bool wide)
{
    unsigned tx = h >> (wide ? 4u : 3u);
    unsigned address = row + (tx & 31u);
    if ((p->bgsc[bg] & 1u) && (tx & 32u)) {
        address += 0x400u;
    }
    return vram_word(p, address);
}

static uint16_t map_entry(const SnesPpu *p, unsigned bg, unsigned h, unsigned v)
{
    return row_entry(p, bg, map_row(p, bg, v, false), h, false);
}

/* Background `bg`'s pixels p0 to p1 (512 a line in hi-res) of line `y`. */
static void draw_bg(const SnesPpu *p, unsigned bg, unsigned y, unsigned p0, unsigned p1,
                    LayerRow *row)
{
    unsigned mode = p->bgmode & 7u, key = mode_key(p);
    unsigned bpp = BPP[mode][bg];
    bool hires = mode == 5u || mode == 6u;
    bool big = (p->bgmode >> (4u + bg)) & 1u;
    bool wide = big || hires, tall = big;
    bool opt = mode == 2u || mode == 4u || mode == 6u;
    unsigned chars = (unsigned)((p->bgnba[bg >> 1] >> ((bg & 1u) * 4u)) & 15u) << 12;
    unsigned hscroll = p->hofs[bg] << (hires ? 1u : 0u), vscroll = p->vofs[bg];
    unsigned palette_base = mode == 0u ? bg * 32u : 0u;
    bool direct = (p->cgwsel & 1u) && bpp == 8u;
    unsigned x = p0, last_entry = 0x10000u, last_address = 0, map = 0, row_v = 0x10000u;
    uint64_t pixels = 0;
    while (x < p1) {
        unsigned h = x + hscroll, v = y + vscroll;
        unsigned fine, run, i, address, tile, palette;
        uint8_t priority;
        uint16_t entry;
        uint64_t pixels_at;
        if (opt) {
            unsigned offset_x = x + (hscroll & 7u);
            if (offset_x >= 8u) {
                unsigned bh = (offset_x - 8u) + (p->hofs[2] & ~7u), bv = p->vofs[2];
                unsigned valid = 0x2000u << bg;
                uint16_t look_h = map_entry(p, 2, bh, bv);
                if (mode == 4u) {
                    if (look_h & valid) {
                        if (!(look_h & 0x8000u)) {
                            h = offset_x + (look_h & ~7u);
                        } else {
                            v = y + look_h;
                        }
                    }
                } else {
                    uint16_t look_v = map_entry(p, 2, bh, bv + 8u);
                    if (look_h & valid) {
                        h = offset_x + (look_h & ~7u);
                    }
                    if (look_v & valid) {
                        v = y + look_v;
                    }
                }
            }
        }
        h &= 0x7FFu;
        v &= 0x3FFu;
        fine = h & 7u;
        run = CORE_MIN(8u - fine, p1 - x);
        if (v != row_v) {
            map = map_row(p, bg, v, tall);
            row_v = v;
        }
        entry = row_entry(p, bg, map, h, wide);
        tile = entry & 0x3FFu;
        {
            unsigned th = h & (wide ? 15u : 7u), tv = v & (tall ? 15u : 7u);
            if (entry & 0x4000u) {
                th ^= wide ? 15u : 7u;
            }
            if (entry & 0x8000u) {
                tv ^= tall ? 15u : 7u;
            }
            tile += (th & 8u) ? 1u : 0u;
            tile += (tv & 8u) ? 16u : 0u;
            address = chars + (tile & 0x3FFu) * bpp * 4u + (tv & 7u);
        }
        if (entry != last_entry || address != last_address) {
            pixels = tile_row(p, address, bpp);
            if (entry & 0x4000u) {
                pixels = reverse(pixels);
            }
            last_entry = entry;
            last_address = address;
        }
        pixels_at = pixels >> (8u * fine);
        palette = (entry >> 10) & 7u;
        priority = (uint8_t)PRIORITY[key][bg][(entry >> 13) & 1u];
        if (pixels_at == 0) {
            memset(row->priority + x, 0, run);
        } else if (direct) {
            for (i = 0; i < run; i++, pixels_at >>= 8) {
                unsigned c = (unsigned)pixels_at & 0xFFu;
                row->color[x + i] = direct_color(c, palette);
                row->index[x + i] = SNES_DIRECT_COLOR;
                row->priority[x + i] = c != 0 ? priority : 0;
            }
        } else {
            unsigned base = (palette_base + (palette << bpp)) & 0xFFu;
            const uint16_t *colors = p->cgram + base;
            for (i = 0; i < run; i++, pixels_at >>= 8) {
                unsigned c = (unsigned)pixels_at & 0xFFu;
                row->color[x + i] = colors[c];
                row->index[x + i] = (uint16_t)(base + c);
                row->priority[x + i] = c != 0 ? priority : 0;
            }
        }
        x += run;
    }
}

/* Mode 7's BG1 (and EXTBG's BG2) pixels x0 to x1 of line `y`. */
static void draw_mode7(const SnesPpu *p, unsigned y, unsigned x0, unsigned x1, LayerRow *bg1,
                       LayerRow *bg2)
{
    int32_t a = p->m7[0], b = p->m7[1], c = p->m7[2], d = p->m7[3];
    int32_t hc = p->m7x, vc = p->m7y;
    int32_t ly = (p->m7sel & 2u) ? 255 - (int32_t)y : (int32_t)y;
    int32_t dh = p->m7hofs - hc, dv = p->m7vofs - vc;
    int32_t origin_x, origin_y;
    unsigned repeat = p->m7sel >> 6, x;
    bool direct = (p->cgwsel & 1u) != 0;
    dh = (dh & 0x2000) ? (dh | ~1023) : (dh & 1023);
    dv = (dv & 0x2000) ? (dv | ~1023) : (dv & 1023);
    origin_x = ((a * dh) & ~63) + ((b * dv) & ~63) + ((b * ly) & ~63) + hc * 256;
    origin_y = ((c * dh) & ~63) + ((d * dv) & ~63) + ((d * ly) & ~63) + vc * 256;
    for (x = x0; x < x1; x++) {
        int32_t lx = (p->m7sel & 1u) ? 255 - (int32_t)x : (int32_t)x;
        int32_t px = (origin_x + a * lx) >> 8, py = (origin_y + c * lx) >> 8;
        bool outside = ((px | py) & ~1023) != 0;
        unsigned tile, color;
        tile = repeat == 3u && outside
                   ? 0u
                   : p->vram[((unsigned)((py >> 3) & 127) * 128u + (unsigned)((px >> 3) & 127))
                             << 1];
        color = repeat == 2u && outside
                    ? 0u
                    : p->vram[((tile << 6 | (unsigned)(py & 7) << 3 | (unsigned)(px & 7)) << 1) +
                              1u];
        bg1->priority[x] = 0;
        if (color != 0) {
            bg1->color[x] = direct ? direct_color(color, 0) : p->cgram[color];
            bg1->index[x] = (uint16_t)(direct ? SNES_DIRECT_COLOR : color);
            bg1->priority[x] = PRIORITY[7][0][0];
        }
        if (bg2 != NULL) {
            bg2->priority[x] = 0;
            if (color & 0x7Fu) {
                bg2->color[x] = p->cgram[color & 0x7Fu];
                bg2->index[x] = (uint16_t)(color & 0x7Fu);
                bg2->priority[x] = PRIORITY[7][1][color >> 7];
            }
        }
    }
}

/* ---- Sprites --------------------------------------------------------------------------- */

/* The sprites' sizes: [small, large][width, height] (heights halved with OBJ interlace). */
static void sprite_sizes(const SnesPpu *p, unsigned sizes[2][2])
{
    unsigned k;
    for (k = 0; k < 2u; k++) {
        sizes[k][0] = OBJ_SIZE[p->obsel >> 5][k][0];
        sizes[k][1] = (unsigned)OBJ_SIZE[p->obsel >> 5][k][1] >> ((p->setini & 2u) ? 1u : 0u);
    }
}

/* Each line's sprites by their rows (obj_rows), made again after OAM, OBSEL or OBJ
 * interlace changed (obj_dirty). */
static void sprite_rows(SnesPpu *p)
{
    unsigned sizes[2][2], index;
    sprite_sizes(p, sizes);
    memset(p->obj_rows, 0, sizeof p->obj_rows);
    for (index = 0; index < 128u; index++) {
        unsigned high = (unsigned)(p->oam[512u + index / 4u] >> ((index & 3u) * 2u));
        unsigned height = sizes[(high >> 1) & 1u][1], top = p->oam[index * 4u + 1u], r;
        for (r = 0; r < height; r++) {
            p->obj_rows[(top + r) & 255u][index >> 3] |= (uint8_t)(1u << (index & 7u));
        }
    }
    p->obj_dirty = false;
}

/* The first sprite compared: OAM's address's when it is rotated (OAMADDH bit 7). */
static unsigned first_sprite(const SnesPpu *p)
{
    return p->oam_priority ? (p->oam_address >> 2) & 127u : 0u;
}

/* Whether a sliver of 8 pixels at x (0-511) is on the screen's width. */
static bool sliver_shown(unsigned x)
{
    return x == 256u || x < 256u || x + 7u >= 512u;
}

/* Whether sprite `index`, on line y by its rows, is on the screen's width (its row in
 * `row`). */
static bool sprite_on_line(const SnesPpu *p, unsigned index, unsigned y, unsigned sizes[2][2],
                           unsigned *row)
{
    const uint8_t *o = p->oam + index * 4u;
    unsigned high = (unsigned)(p->oam[512u + index / 4u] >> ((index & 3u) * 2u));
    unsigned x = o[0] | (high & 1u) << 8;
    if (x > 256u && x + sizes[(high >> 1) & 1u][0] - 1u < 512u) {
        return false;
    }
    *row = (y - o[1]) & 255u;
    return true;
}

/* The sprites in range of line y of the first `compared` from the first sprite (their rows
 * hold y and they are on the screen's width), their indexes and rows in found and rows; how
 * many, at most 33 (the 33rd: the range's overflow). */
static unsigned sprites_in_range(SnesPpu *p, unsigned y, unsigned compared,
                                 uint8_t found[33], unsigned rows[33])
{
    unsigned count = 0, k = 0, first = first_sprite(p), sizes[2][2];
    const uint8_t *on;
    if (!expand_ready) {
        expand_init();
    }
    if (p->obj_dirty) {
        sprite_rows(p);
    }
    on = p->obj_rows[y & 255u];
    sprite_sizes(p, sizes);
    while (k < compared) {   /* from the first sprite, its rows' bits a byte at a time */
        unsigned index = (first + k) & 127u, row;
        unsigned bits = (unsigned)on[index >> 3] >> (index & 7u);
        if (bits == 0) {
            k += 8u - (index & 7u);
            continue;
        }
        k += LOWEST[bits];
        if (k >= compared) {
            break;
        }
        index = (first + k) & 127u;
        k++;
        if (!sprite_on_line(p, index, y, sizes, &row)) {
            continue;
        }
        found[count] = (uint8_t)index;
        rows[count] = row;
        if (++count == 33u) {
            break;
        }
    }
    return count;
}

/* The sprites on line `line` (compared with the line before), drawn into obj_*. */
void snes_ppu_sprites(SnesMachine *m, unsigned line)
{
    SnesPpu *p = &m->ppu;
    uint8_t in_range[33];
    unsigned rows[33];
    unsigned count, slivers = 0;
    unsigned base = (unsigned)(p->obsel & 7u) << 13;
    unsigned gap = (unsigned)(((p->obsel >> 3) & 3u) + 1u) << 12;
    bool interlace = (p->setini & 2u) != 0;
    count = sprites_in_range(p, line - 1u, 128u, in_range, rows);
    if (count > 32u) {
        p->range_over = true;
        count = 32u;
    }
    memset(p->obj_color, 0, sizeof p->obj_color);
    p->obj_line = line;
    while (count > 0) {
        unsigned index = in_range[--count];
        const uint8_t *o = p->oam + index * 4u;
        unsigned high = (unsigned)(p->oam[512u + index / 4u] >> ((index & 3u) * 2u));
        unsigned size = (high >> 1) & 1u;
        unsigned width = OBJ_SIZE[p->obsel >> 5][size][0];
        unsigned height = OBJ_SIZE[p->obsel >> 5][size][1];
        unsigned x = o[0] | (high & 1u) << 8;
        unsigned attr = o[3];
        unsigned r = rows[count], t, tiles = width >> 3;
        if (interlace) {
            r = r << 1 | (m->field ? 1u : 0u);
        }
        if (attr & 0x80u) {
            r = height - 1u - r;
        }
        for (t = 0; t < tiles; t++) {
            unsigned sx = (x + t * 8u) & 511u;
            unsigned col = (attr & 0x40u) ? tiles - 1u - t : t;
            unsigned name = o[2], address, i, palette, priority;
            uint64_t pixels;
            if (!sliver_shown(sx)) {
                continue;
            }
            if (++slivers > 34u) {
                p->time_over = true;
                return;
            }
            name = (((name >> 4) + (r >> 3)) & 15u) << 4 | ((name + col) & 15u);
            address = base + ((attr & 1u) ? gap : 0u) + (name << 4) + (r & 7u);
            pixels = tile_row(p, address, 4);
            palette = 128u + ((attr >> 1) & 7u) * 16u;
            priority = (attr >> 4) & 3u;
            for (i = 0; i < 8u; i++) {
                unsigned px = (sx + i) & 511u;
                unsigned c = (unsigned)(pixels >> (8u * ((attr & 0x40u) ? 7u - i : i))) & 0xFFu;
                if (px < WIDTH && c != 0) {
                    p->obj_color[px] = (uint8_t)(palette + c);
                    p->obj_priority[px] = (uint8_t)priority;
                }
            }
        }
    }
}

/* The sprite being fetched at H h of a line whose sprites in range are found[0..count-1]:
 * from FETCH_H, last to first, each its slivers' time (8 cycles each, 34 in all). */
static unsigned sprite_fetched(const SnesPpu *p, const uint8_t *found, unsigned count,
                               unsigned h)
{
    unsigned t = FETCH_H, slivers = 0, reading = found[count - 1u];
    while (count > 0 && t <= h) {
        unsigned index = found[--count];
        unsigned high = (unsigned)(p->oam[512u + index / 4u] >> ((index & 3u) * 2u));
        unsigned width = OBJ_SIZE[p->obsel >> 5][(high >> 1) & 1u][0];
        unsigned x = p->oam[index * 4u] | (high & 1u) << 8, tile;
        reading = index;
        for (tile = 0; tile < width >> 3 && slivers < 34u; tile++) {
            if (sliver_shown((x + tile * 8u) & 511u)) {
                slivers++;
                t += 8u;
            }
        }
    }
    return reading;
}

unsigned snes_ppu_oam_reading(SnesMachine *m, unsigned line, unsigned h)
{
    SnesPpu *p = &m->ppu;
    uint8_t found[33];
    unsigned rows[33], count;
    for (;;) {
        count = sprites_in_range(p, line, h >= 1016u ? 128u : h / 8u + 1u, found, rows);
        if (count > 0) {
            if (h < FETCH_H || line + 1u >= m->vdisp) {   /* the picture's last: no fetch */
                return found[count - 1u];
            }
            return sprite_fetched(p, found, CORE_MIN(count, 32u), h);
        }
        if (line == 0) {
            return p->oam_reading;
        }
        line--;
        h = ~0u;
    }
}

uint8_t snes_ppu_cgram_reading(const SnesPpu *p, unsigned x)
{
    while (x > 0) {
        x--;
        if (p->main.layer[x] == SNES_LAYER_BACK) {
            return 0;
        }
        if (p->main.index[x] != SNES_DIRECT_COLOR) {
            return (uint8_t)p->main.index[x];
        }
        if (p->sub.layer[x] == SNES_LAYER_BACK) {
            return 0;
        }
        if (p->sub.index[x] != SNES_DIRECT_COLOR) {
            return (uint8_t)p->sub.index[x];
        }
    }
    return 0;
}

/* ---- The screens ----------------------------------------------------------------------- */

/* A layer's row put on the main and sub screens, pixels x0 to x1 (p0 to p1 of the row:
 * hi-res rows give the main screen their odd pixels and the sub screen their even ones). */
/* A layer's pixels kept on screen s (0 main, 1 sub) from x0 to x1: FFh, 00h where its
 * window hides them (TMW, TSW); NULL when nothing is hidden. */
static const uint8_t *layer_keep(const SnesPpu *p, unsigned layer, unsigned s, unsigned x0,
                                 unsigned x1, uint8_t *keep)
{
    unsigned x;
    if (!(((s == 0 ? p->tmw : p->tsw) >> layer) & 1u)) {
        return NULL;
    }
    for (x = x0; x < x1; x++) {
        keep[x] = window_at(p, layer, x) ? 0x00u : 0xFFu;
    }
    return keep;
}

/* A pixel put on a screen when it is above what is there. */
static void put(SnesScreenLine *screen, unsigned x, unsigned priority, uint16_t color,
                uint16_t index, unsigned layer)
{
    if (priority > screen->priority[x]) {
        screen->priority[x] = (uint8_t)priority;
        screen->color[x] = color;
        screen->index[x] = index;
        screen->layer[x] = (uint8_t)layer;
    }
}

static void put_layer(SnesPpu *p, unsigned layer, const LayerRow *row, unsigned x0,
                      unsigned x1, bool hires)
{
    unsigned x, s;
    uint8_t buffer[WIDTH];
    for (s = 0; s < 2u; s++) {
        SnesScreenLine *screen = s == 0 ? &p->main : &p->sub;
        unsigned stride = hires ? 2u : 1u, at = hires ? 2u * x0 + (s == 0 ? 1u : 0u) : x0;
        const uint8_t *keep;
        if (!(((s == 0 ? p->tm : p->ts) >> layer) & 1u)) {
            continue;
        }
        keep = layer_keep(p, layer, s, x0, x1, buffer);
        if (keep == NULL) {
            for (x = x0; x < x1; x++, at += stride) {
                put(screen, x, row->priority[at], row->color[at], row->index[at], layer);
            }
        } else {
            for (x = x0; x < x1; x++, at += stride) {
                put(screen, x, row->priority[at] & keep[x], row->color[at], row->index[at],
                    layer);
            }
        }
    }
}

static void put_sprites(SnesPpu *p, unsigned x0, unsigned x1)
{
    unsigned key = mode_key(p), x, s;
    uint8_t buffer[WIDTH];
    for (s = 0; s < 2u; s++) {
        SnesScreenLine *screen = s == 0 ? &p->main : &p->sub;
        const uint8_t *keep;
        if (!(((s == 0 ? p->tm : p->ts) >> SNES_LAYER_OBJ) & 1u)) {
            continue;
        }
        keep = layer_keep(p, SNES_LAYER_OBJ, s, x0, x1, buffer);
        for (x = x0; x < x1; x++) {
            unsigned c = p->obj_color[x], priority;
            if (c == 0 || (keep != NULL && keep[x] == 0)) {
                continue;
            }
            priority = PRIORITY[key][4][p->obj_priority[x]];
            put(screen, x, priority, p->cgram[c], (uint16_t)c,
                c >= 192u ? SNES_LAYER_OBJ : SNES_LAYER_OBJ_LOW);
        }
    }
}

/* The horizontal mosaic: each block the color of its first pixel (the row drawn from the
 * block's start). */
static void mosaic_row(LayerRow *row, unsigned p0, unsigned p1, unsigned block)
{
    unsigned x;
    for (x = p0; x < p1; x++) {
        unsigned from = x - x % block;
        row->color[x] = row->color[from];
        row->index[x] = row->index[from];
        row->priority[x] = row->priority[from];
    }
}

static uint16_t blend(uint16_t a, uint16_t b, bool subtract, bool halve)
{
    unsigned x = a, y = b;
    if (!subtract) {
        unsigned sum, carry;
        if (halve) {
            return (uint16_t)((x + y - ((x ^ y) & 0x0421u)) >> 1);
        }
        sum = x + y;
        carry = (sum - ((x ^ y) & 0x0421u)) & 0x8420u;
        return (uint16_t)((sum - carry) | (carry - (carry >> 5)));
    } else {
        unsigned diff = x - y + 0x8420u;
        unsigned borrow = (diff - ((x ^ y) & 0x8420u)) & 0x8420u;
        unsigned v = (diff - borrow) & (borrow - (borrow >> 5));
        return (uint16_t)(halve ? (v & 0x7BDEu) >> 1 : v & 0x7FFFu);
    }
}

/* CGWSEL's regions (0 never, 1 outside the color window, 2 inside, 3 always). */
static bool region(unsigned mode, bool inside)
{
    return mode == 3u || (mode == 1u && !inside) || (mode == 2u && inside);
}

/* Pixel x's color: the main screen's over the sub screen's (or the fixed color) with color
 * math, `inside` the color window; what it did kept in p->math for the next pixel's left
 * half. */
/* Color math's settings for a segment, from CGWSEL and CGADSUB. */
typedef struct Compose {
    unsigned clip;       /* where the main screen is black: CGWSEL's 7-6 */
    unsigned prevent;    /* where math is off: CGWSEL's 5-4 */
    bool     black[2];   /* by clip, [outside, inside] the color window */
    bool     off[2];     /* by prevent, the same */
    unsigned layers;     /* the layers math is on for (CGADSUB's 5-0, OBJ_LOW never) */
    bool     sub;        /* the sub screen added (else the fixed color) */
    bool     subtract;
    bool     halve;
} Compose;

static void compose_init(const SnesPpu *p, Compose *c)
{
    unsigned inside;
    c->clip = p->cgwsel >> 6;
    c->prevent = (p->cgwsel >> 4) & 3u;
    for (inside = 0; inside < 2u; inside++) {
        c->black[inside] = region(c->clip, inside != 0);
        c->off[inside] = region(c->prevent, inside != 0);
    }
    c->layers = p->cgadsub & 0x3Fu;
    c->sub = (p->cgwsel & 2u) != 0;
    c->subtract = (p->cgadsub & 0x80u) != 0;
    c->halve = (p->cgadsub & 0x40u) != 0;
}

static uint16_t pixel(SnesPpu *p, const Compose *c, unsigned x, bool inside)
{
    SnesMath *math = &p->math;
    unsigned layer = p->main.layer[x];
    bool black = c->black[inside];
    bool enable = ((c->layers >> layer) & 1u) && !c->off[inside];
    bool screen = c->sub && p->sub.layer[x] != SNES_LAYER_BACK;
    uint16_t above = black ? 0 : p->main.color[x];
    math->enable = enable;
    math->clear = !black;
    math->screen = screen;
    math->halve = c->halve && !black && (screen || !c->sub);
    math->color = p->main.color[x];
    if (!enable) {
        return above;
    }
    return blend(above, screen ? p->sub.color[x] : p->fixed, c->subtract, math->halve);
}

/* Hi-res's and pseudo hi-res's left half of pixel x: the sub screen's pixel (its backdrop
 * CGRAM's color 0) with the color math of the main screen's pixel before (none at a line's
 * start), as higan has it (its pipeline: the sub screen's pixel out before the main
 * screen's), PeterLemon's pictures to the pixel. */
static uint16_t left_half(const SnesPpu *p, const Compose *c, unsigned x)
{
    const SnesMath *math = &p->math;
    uint16_t below = p->sub.layer[x] == SNES_LAYER_BACK ? p->cgram[0] : p->sub.color[x];
    if (!math->clear) {
        below = 0;
    }
    if (!math->enable) {
        return below;
    }
    return blend(below, math->screen ? math->color : p->fixed, c->subtract, math->halve);
}

/* Brightness (INIDISP's 0-15): each component scaled by (brightness + 1) / 16. */
static uint16_t light(uint16_t c, unsigned brightness)
{
    unsigned s = brightness + 1u;
    return (uint16_t)(((c & 31u) * s >> 4) | (((c >> 5) & 31u) * s >> 4) << 5 |
                      (((c >> 10) & 31u) * s >> 4) << 10);
}

void snes_ppu_draw(SnesMachine *m, unsigned line, unsigned x0, unsigned x1)
{
    SnesPpu *p = &m->ppu;
    unsigned mode = p->bgmode & 7u, x, bg, bright = p->inidisp & 15u;
    bool hires = mode == 5u || mode == 6u;
    bool split = hires || (p->setini & 8u);
    unsigned row = (line - 1u) * 2u + (m->interlace && m->field ? 1u : 0u);
    uint16_t *out = p->picture[row];
    unsigned y = line, block = (unsigned)(p->mosaic >> 4) + 1u;
    Compose c;
    bool windowed;
    LayerRow layer, extra;
    if (!expand_ready) {
        expand_init();
    }
    if (p->inidisp & 0x80u) {   /* forced blank: no sprites evaluated either */
        memset(out + 2u * x0, 0, (x1 - x0) * 2u * sizeof *out);
        return;
    }
    if (p->obj_line != line) {
        snes_ppu_sprites(m, line);
    }
    for (x = x0; x < x1; x++) {
        p->main.color[x] = p->cgram[0];
        p->sub.color[x] = p->fixed;
    }
    memset(p->main.priority + x0, 0, x1 - x0);
    memset(p->sub.priority + x0, 0, x1 - x0);
    memset(p->main.layer + x0, SNES_LAYER_BACK, x1 - x0);
    memset(p->sub.layer + x0, SNES_LAYER_BACK, x1 - x0);
    if (hires && m->interlace) {
        y = line * 2u + (m->field ? 1u : 0u);
    }
    if (mode == 7u) {
        bool ext = (p->setini & 0x40u) != 0;
        unsigned y7 = (p->mosaic & 1u) ? p->mosaic_line : line;
        unsigned m0 = x0 - x0 % block;
        draw_mode7(p, y7, m0, x1, &layer, ext ? &extra : NULL);
        if (p->mosaic & 1u) {
            mosaic_row(&layer, x0, x1, block);
        }
        put_layer(p, 0, &layer, x0, x1, false);
        if (ext) {
            if (p->mosaic & 2u) {
                mosaic_row(&extra, x0, x1, block);
            }
            put_layer(p, 1, &extra, x0, x1, false);
        }
    } else {
        for (bg = 0; bg < 4u; bg++) {
            unsigned bit = 1u << bg, p0, p1, by = y;
            bool mosaic = (p->mosaic & bit) != 0;
            if (BPP[mode][bg] == 0 || !((p->tm | p->ts) & bit)) {
                continue;
            }
            p0 = hires ? 2u * x0 : x0;
            p1 = hires ? 2u * x1 : x1;
            if (mosaic) {
                unsigned b = hires ? 2u * block : block;
                by = p->mosaic_line;   /* interlaced hi-res: the block's even row, both fields */
                if (hires && m->interlace) {
                    by *= 2u;
                }
                draw_bg(p, bg, by, p0 - p0 % b, p1, &layer);
                mosaic_row(&layer, p0, p1, b);
            } else {
                draw_bg(p, bg, by, p0, p1, &layer);
            }
            put_layer(p, bg, &layer, x0, x1, hires);
        }
    }
    put_sprites(p, x0, x1);
    compose_init(p, &c);
    windowed = c.clip == 1u || c.clip == 2u || c.prevent == 1u || c.prevent == 2u;
    if (!split && c.clip == 0 && c.layers == 0) {   /* no color math */
        for (x = x0; x < x1; x++) {
            uint16_t color = bright != 15u ? light(p->main.color[x], bright) : p->main.color[x];
            out[2u * x] = out[2u * x + 1u] = color;
        }
        return;
    }
    for (x = x0; x < x1; x++) {
        bool inside = windowed && window_at(p, 5, x);
        uint16_t left = split ? left_half(p, &c, x) : 0, dot = pixel(p, &c, x, inside);
        if (!split) {
            left = dot;
        }
        if (bright != 15u) {
            dot = light(dot, bright);
            left = light(left, bright);
        }
        out[2u * x] = left;
        out[2u * x + 1u] = dot;
    }
}
