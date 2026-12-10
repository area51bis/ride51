/*
 * emu/tms9918/tms9918_mode4.c - The Sega chips' mode 4 (17 §4): the
 * background of 8 x 8 tiles of 4 bits with its scrolls, priorities and
 * palettes, 64 sprites (eight a line), the left column's mask. Sources:
 * Charles MacDonald's VDP document (2002) and SMS Power's register pages.
 */
#include "emu/tms9918/tms9918_internal.h"

#include "core/bytes.h"

#include <string.h>

#define NAME_HFLIP    0x0200u
#define NAME_VFLIP    0x0400u
#define NAME_PALETTE  0x0800u
#define NAME_PRIORITY 0x1000u
#define SPRITE_END    0xD0u
#define SPRITES       64u
#define SHORT_ROWS    224u      /* 192 lines: the name table's rows wrap here */

#define FRONT      0x80u        /* a background pixel's byte: in front of sprites */

/* A tile row's eight colors (0-15), a byte each, the leftmost first. */
CORE_INLINE uint64_t tile_row(const Tms9918 *t, unsigned at, bool flip)
{
    const uint8_t *b = t->vram + (at & (TMS_VRAM_SIZE - 1u));
    return tms_expand(b[0], flip) | tms_expand(b[1], flip) << 1 | tms_expand(b[2], flip) << 2 |
           tms_expand(b[3], flip) << 3;
}

static bool tall(const Tms9918 *t)
{
    return t->layout.active > 192u;
}

/* The background into `p`: CRAM indices, FRONT set where it shows in front of sprites. Built
 * in the name table's order, then turned by the horizontal scroll. */
static void background(Tms9918 *t, unsigned y, uint8_t *p)
{
    unsigned base = tall(t) ? (((t->reg[2] & 0x0Cu) << 10) | 0x0700u)
                            : ((t->reg[2] & 0x0Eu) << 10);
    unsigned hscroll = (y < 16u && (t->reg[0] & TMS_R0_HOLD_H)) ? 0u : t->hscroll;
    unsigned rows[2], k, n;
    uint8_t bg[256];
    rows[0] = tall(t) ? (y + t->vscroll) & 0xFFu : (y + t->vscroll) % SHORT_ROWS;
    rows[1] = y;                                  /* the held columns' */
    for (k = 0; k < 2; k++) {
        unsigned row = rows[k] >> 3;
        if (t->chip->masks && !(t->reg[2] & 0x01u)) {
            row &= ~0x10u;
        }
        t->line_names[k] = (uint16_t)(base + row * 64u);
    }
    t->line_rows = 0;
    for (n = 0; n < 32; n++) {
        unsigned held = ((t->reg[0] & TMS_R0_HOLD_V) && ((n * 8u + hscroll) & 0xFFu) >= 192u);
        unsigned at = t->line_names[held] + n * 2u;
        unsigned entry = t->vram[at] | (unsigned)t->vram[at + 1u] << 8;
        unsigned r = (entry & NAME_VFLIP) ? 7u - (rows[held] & 7u) : rows[held] & 7u;
        uint64_t pix = tile_row(t, (entry & 0x1FFu) * 32u + r * 4u, (entry & NAME_HFLIP) != 0);
        uint64_t front = (entry & NAME_PRIORITY) ? (pix + TMS_BYTES_7F) & TMS_BYTES_80 : 0u;
        pix |= front | ((entry & NAME_PALETTE) ? 16u * TMS_BYTES_1 : 0u);
        core_put_le64(bg + n * 8u, pix);
        t->line_rows |= (uint8_t)(1u << r);
    }
    memcpy(p + hscroll, bg, 256u - hscroll);
    memcpy(p, bg + 256u - hscroll, hscroll);
}

static unsigned sprite_height(const Tms9918 *t)
{
    return ((t->reg[1] & TMS_R1_SIZE) ? 16u : 8u) << (t->reg[1] & TMS_R1_MAG);
}

/* The sprites on line `y`: the first eight; with `overflow`, the ninth's flag. */
static void evaluate(Tms9918 *t, unsigned y, bool overflow)
{
    unsigned table = (t->reg[5] & 0x7Eu) << 7, height = sprite_height(t), i;
    t->sprite_count = 0;
    for (i = 0; i < SPRITES; i++) {
        uint8_t sy = t->vram[table + i];
        if (sy == SPRITE_END && !tall(t)) {
            break;
        }
        if (((y - sy - 1u) & 0xFFu) >= height) {
            continue;
        }
        if (t->sprite_count == TMS_SPRITES_MAX) {
            if (overflow) {
                t->status |= TMS_STATUS_5S;
            }
            break;
        }
        t->sprites[t->sprite_count++] = (uint8_t)i;
    }
}

/* The X and tile pairs' address: the table's second half (the 315-5124: its first while R5
 * bit 0 is clear). */
static unsigned pairs_of(const Tms9918 *t)
{
    unsigned table = (t->reg[5] & 0x7Eu) << 7;
    return (t->chip->masks && !(t->reg[5] & 0x01u)) ? table : table + 0x80u;
}

/* The line's sprites over `p` (unless the background is in front), lower numbers in front. */
static void sprites(Tms9918 *t, unsigned y, uint8_t *p, uint8_t *hit)
{
    unsigned table = (t->reg[5] & 0x7Eu) << 7, pairs = pairs_of(t), zoom = t->reg[1] & TMS_R1_MAG;
    int shift = (t->reg[0] & TMS_R0_SHIFT) ? 8 : 0;
    uint8_t taken[256];
    unsigned k;
    memset(taken, 0, sizeof taken);
    for (k = 0; k < t->sprite_count; k++) {
        unsigned s = t->sprites[k], row, tile, wide, width, i;
        int x0 = (int)t->vram[pairs + s * 2u] - shift;
        uint8_t pix[8];
        uint64_t row_bytes;
        tile = t->vram[pairs + s * 2u + 1u] | ((t->reg[6] & 0x04u) ? 0x100u : 0u);
        if (t->reg[1] & TMS_R1_SIZE) {
            tile &= ~1u;
        }
        row = ((y - t->vram[table + s] - 1u) & 0xFFu) >> zoom;
        tile += row >> 3;
        t->line_rows |= (uint8_t)(1u << (row & 7u));
        row_bytes = tile_row(t, tile * 32u + (row & 7u) * 4u, false);
        core_put_le64(pix, row_bytes);
        wide = (zoom && (!t->chip->masks || k < 4u)) ? 1u : 0u;   /* the 315-5124: four */
        width = 8u << wide;
        for (i = 0; i < width; i++) {
            int px = x0 + (int)i;
            unsigned c;
            if (px < 0 || px > 255) {
                continue;
            }
            c = pix[i >> wide];
            if (c == 0) {
                continue;
            }
            if (taken[px]) {
                hit[px] = 1;
                continue;
            }
            taken[px] = 1;
            if (!(p[px] & FRONT)) {
                p[px] = (uint8_t)(16u + c);
            }
        }
    }
}

void tms_mode4_evaluate(Tms9918 *t, unsigned y)
{
    evaluate(t, y, true);
}

void tms_mode4_line(Tms9918 *t, unsigned y, bool evaluated, uint8_t *p, uint8_t *hit)
{
    background(t, y, p);
    if (!evaluated) {
        evaluate(t, y, true);
    }
    sprites(t, y, p, hit);
    if (t->reg[0] & TMS_R0_MASK_COL) {
        memset(p, tms_backdrop(t), 8);
    }
}

void tms_mode4_border(Tms9918 *t, unsigned v, uint8_t *hit)
{
    uint8_t unseen[256];
    evaluate(t, v, false);
    if (t->sprite_count >= 2u) {
        memset(unseen, 0, sizeof unseen);
        sprites(t, v, unseen, hit);
    }
}

bool tms_mode4_reads(const Tms9918 *t, unsigned address)
{
    unsigned table = (t->reg[5] & 0x7Eu) << 7;
    if (address - t->line_names[0] < 64u || address - t->line_names[1] < 64u ||
        address - table < 256u) {
        return true;
    }
    return (t->line_rows >> ((address >> 2) & 7u)) & 1u;
}
