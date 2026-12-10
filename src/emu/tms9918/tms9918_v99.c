/*
 * emu/tms9918/tms9918_v99.c - The V9938's own (16 §12): its bitmap modes,
 * graphics 4-7 (6 and 7 with VRAM's two banks interleaved), and sprites
 * mode 2 (eight a line, a color a line, CC, IC, EC). Source: openMSX
 * (BitmapConverter, SpriteChecker, SpriteConverter, VDPVRAM, VDP).
 */
#include "emu/tms9918/tms9918_internal.h"

#include <string.h>

#define SPRITE_CC 0x40u         /* a sprite's color byte: ORed into the one before */
#define SPRITE_IC 0x20u         /* no collision */
#define SPRITE_EC 0x80u         /* 32 pixels left */

/* Graphics 7's sprite colors as its own bytes (GGGRRRBB): the V9938 data book's sixteen
 * (page 98). */
static const uint8_t G7_SPRITE_COLORS[16] = {
    0x00, 0x01, 0x0C, 0x0D, 0x60, 0x61, 0x6C, 0x6D,
    0x9D, 0x03, 0x1C, 0x1F, 0xE0, 0xE3, 0xFC, 0xFF,
};

/* The first logical VRAM byte bitmap line `y` (0-255, scrolled) shows: R2's page bits, its
 * low bits masking y's; R2's bit 5 (the odd page) unless the blink (R13) or E/O (R9, the
 * even field) shows the even page. 128 bytes a line; 256 in graphics 6 and 7. */
static uint32_t bitmap_line(const Tms9918 *t, unsigned y)
{
    bool planar = t->planar;
    unsigned names = (unsigned)t->reg[2] << 10 | 0x3FFu;
    unsigned page = (!(t->reg[9] & TMS_R9_EO) || t->odd) && !t->blink ? 0x100u : 0u;
    unsigned line = (names >> 7) & ((planar ? 0u : 0x200u) | page | y);
    return (line << (planar ? 8 : 7)) & t->vram_mask;
}

/* A 4-bit pixel's palette index: 0 the backdrop unless TP. */
static void nibble_map(const Tms9918 *t, uint8_t *map)
{
    unsigned i;
    for (i = 0; i < 16; i++) {
        map[i] = (uint8_t)i;
    }
    map[0] = (t->reg[8] & TMS_R8_TP) ? 0u : (uint8_t)(t->reg[7] & 0x0Fu);
}

void tms_line_g4(const Tms9918 *t, unsigned y, uint8_t *p)
{
    const uint8_t *v = t->vram + bitmap_line(t, y);
    uint8_t map[16];
    unsigned i;
    nibble_map(t, map);
    for (i = 0; i < 128; i++) {
        p[2u * i] = map[v[i] >> 4];
        p[2u * i + 1u] = map[v[i] & 0x0Fu];
    }
}

/* 512 half pixels of 2 bits; color 0 the backdrop's half (R7's bits 3-2 the even ones', 1-0
 * the odd ones') unless TP. */
void tms_line_g5(const Tms9918 *t, unsigned y, uint8_t *p)
{
    const uint8_t *v = t->vram + bitmap_line(t, y);
    unsigned back = (t->reg[8] & TMS_R8_TP) ? 0u : t->reg[7];
    uint8_t even[4] = { 0, 1, 2, 3 }, odd[4] = { 0, 1, 2, 3 };
    unsigned i;
    even[0] = (uint8_t)((back >> 2) & 3u);
    odd[0] = (uint8_t)(back & 3u);
    for (i = 0; i < 128; i++) {
        p[4u * i] = even[v[i] >> 6];
        p[4u * i + 1u] = odd[(v[i] >> 4) & 3u];
        p[4u * i + 2u] = even[(v[i] >> 2) & 3u];
        p[4u * i + 3u] = odd[v[i] & 3u];
    }
}

/* 512 half pixels of 4 bits, two from the even bank's byte, two from the odd one's. */
void tms_line_g6(const Tms9918 *t, unsigned y, uint8_t *p)
{
    uint32_t at = bitmap_line(t, y) >> 1;
    const uint8_t *v0 = t->vram + at, *v1 = t->vram + TMS_PLANAR_BANK + at;
    uint8_t map[16];
    unsigned i;
    nibble_map(t, map);
    for (i = 0; i < 128; i++) {
        p[4u * i] = map[v0[i] >> 4];
        p[4u * i + 1u] = map[v0[i] & 0x0Fu];
        p[4u * i + 2u] = map[v1[i] >> 4];
        p[4u * i + 3u] = map[v1[i] & 0x0Fu];
    }
}

/* 256 pixels of a byte (GGGRRRBB), the banks' in turn; no transparency. */
void tms_line_g7(const Tms9918 *t, unsigned y, uint8_t *p)
{
    uint32_t at = bitmap_line(t, y) >> 1;
    const uint8_t *v0 = t->vram + at, *v1 = t->vram + TMS_PLANAR_BANK + at;
    unsigned i;
    for (i = 0; i < 128; i++) {
        p[2u * i] = v0[i];
        p[2u * i + 1u] = v1[i];
    }
}

bool tms_bitmap_reads(const Tms9918 *t, unsigned y, uint32_t address)
{
    return address - bitmap_line(t, y) < (t->planar ? 256u : 128u);
}

/* ---- Sprites, mode 2 ---- */

typedef struct Sprite2 {
    int      x;                 /* its first pixel on the line (clipped: 0-255) */
    uint32_t pattern;           /* its line's pixels from x, bit 31 first (magnified: doubled),
                                 * none past the line's */
    uint8_t  color;             /* its line's color byte */
} Sprite2;

/* The top 16 bits of `bits` each twice. */
static uint32_t doubled(uint32_t bits)
{
    uint32_t a = bits >> 16;
    a = (a | a << 8) & 0x00FF00FFu;
    a = (a | a << 4) & 0x0F0F0F0Fu;
    a = (a | a << 2) & 0x33333333u;
    a = (a | a << 1) & 0x55555555u;
    return a | a << 1;
}

/* A sprite's pixels from `x` clipped to the line's 256: `x` moved to 0 if left of it. */
static uint32_t clipped(int *x, uint32_t pattern)
{
    if (*x < 0) {
        pattern = *x <= -32 ? 0u : pattern << -*x;
        *x = 0;
    }
    return *x > 224 ? pattern & ~(0xFFFFFFFFu >> (256 - *x)) : pattern;
}

/* The line's sprites read: their place, pixels and color; a color 0 after the last (the
 * CC's merging stops there). */
static unsigned read_sprites(const Tms9918 *t, unsigned y, Sprite2 *s)
{
    unsigned attributes = tms_attribute_base(t), patterns = tms_sprite_pattern_base(t);
    unsigned mag = t->reg[1] & TMS_R1_MAG, wide = t->reg[1] & TMS_R1_SIZE, k;
    for (k = 0; k < t->sprite_count; k++) {
        unsigned i = t->sprites[k];
        unsigned a = tms_masked(attributes, 7, 10, 512u + i * 4u);
        unsigned row = ((y - tms_sprite_byte(t, a) - 1u) & 0xFFu) >> mag;
        unsigned name = tms_sprite_byte(t, a + 2u) & (wide ? 0xFCu : 0xFFu);
        unsigned at = patterns + name * 8u + row;
        uint32_t bits = (uint32_t)tms_sprite_byte(t, at) << 24 |
                        (wide ? (uint32_t)tms_sprite_byte(t, at + 16u) << 16 : 0u);
        s[k].color = tms_sprite_byte(t, tms_masked(attributes, 7, 10, i * 16u + row));
        s[k].x = (int)tms_sprite_byte(t, a + 1u) - ((s[k].color & SPRITE_EC) ? 32 : 0);
        s[k].pattern = clipped(&s[k].x, mag ? doubled(bits) : bits);
    }
    s[k].color = 0;
    return k;
}

/* A sprite color's bytes in a line held in `form`: graphics 5's two halves its bits 3-2 and
 * 1-0, graphics 7's its own sixteen. */
static void sprite_bytes(TmsForm form, unsigned color, uint8_t *out)
{
    out[0] = out[1] = (uint8_t)color;
    if (form == TMS_FORM_G5) {
        out[0] = (uint8_t)(color >> 2);
        out[1] = (uint8_t)(color & 3u);
    } else if (form == TMS_FORM_G7) {
        out[0] = G7_SPRITE_COLORS[color];
    }
}

/* Drawn back to front; a sprite's CC followers OR their colors into its pixels, a CC sprite
 * shown alone where none is under it (openMSX's SpriteConverter), none before the line's first
 * without CC; color 0 not drawn unless TP. CC, IC and color 0 (unless TP) never collide. */
void tms_sprites2(const Tms9918 *t, unsigned y, TmsForm form, uint8_t *p, uint8_t *hit)
{
    Sprite2 s[TMS_SPRITES_MAX + 1u];
    unsigned count = read_sprites(t, y, s), first = 0, k;
    bool wide = form == TMS_FORM_HALVES || form == TMS_FORM_G5;
    bool tp = (t->reg[8] & TMS_R8_TP) != 0;
    uint8_t out[16][2], any[256];
    for (k = 0; k < 16; k++) {
        sprite_bytes(form, k, out[k]);
    }
    memset(any, 0, sizeof any);
    while (first < count && (s[first].color & SPRITE_CC)) {
        first++;
    }
    for (k = count; k-- > first;) {
        unsigned c = s[k].color & 0x0Fu;
        bool collides = !(s[k].color & (SPRITE_CC | SPRITE_IC));
        uint32_t bits;
        unsigned px;
        if (c == 0 && !tp) {
            continue;
        }
        for (bits = s[k].pattern, px = (unsigned)s[k].x; bits != 0; bits <<= 1, px++) {
            unsigned color = c, j;
            if (!(bits & 0x80000000u)) {
                continue;
            }
            for (j = k + 1u; s[j].color & SPRITE_CC; j++) {
                unsigned shift = px - (unsigned)s[j].x;
                if (shift < 32u && (s[j].pattern << shift & 0x80000000u)) {
                    color |= s[j].color & 0x0Fu;
                }
            }
            if (wide) {
                p[2u * px] = out[color][0];
                p[2u * px + 1u] = out[color][1];
            } else {
                p[px] = out[color][0];
            }
            if (collides) {
                hit[px] |= any[px];
                any[px] = 1;
            }
        }
    }
}
