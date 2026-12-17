/*
 * emu/gb/gb_ppu.c - The PPU (see gb_ppu.h).
 *
 * Positions are dots since the frame's start. A line's mode 3 ends at a
 * dot its timing gives (line_timing: SCX's fine scroll, the window, the
 * sprites' stalls); the line being drawn keeps its own, a line to come is
 * computed from the state now (asked again by the machine when the
 * registers or OAM change).
 *
 * STAT's line is constant between a line's boundaries (its dots 4, 8 and
 * 12, mode 3's start and end): its next rise is found by stepping over
 * them, a frame at most.
 */
#include "emu/gb/gb_ppu.h"

#include <string.h>

#define STAT_MODE0 0x08u
#define STAT_MODE1 0x10u
#define STAT_MODE2 0x20u
#define STAT_LYC   0x40u
#define STAT_INTS  0x78u
#define STAT_EQUAL 0x04u

#define LCDC_BG       0x01u    /* the background and the window (the DMG) */
#define LCDC_OBJ      0x02u
#define LCDC_TALL     0x04u
#define LCDC_BG_MAP   0x08u
#define LCDC_TILES    0x10u    /* tiles 0-255 from 8000h, else -128..127 round 9000h */
#define LCDC_WINDOW   0x20u
#define LCDC_WIN_MAP  0x40u

#define ATTR_BEHIND   0x80u    /* sprites' and (the Color) the maps' attributes */
#define ATTR_YFLIP    0x40u
#define ATTR_XFLIP    0x20u
#define ATTR_OBP1     0x10u
#define ATTR_BANK     0x08u    /* the Color's */
#define ATTR_PALETTE  0x07u
#define OBJ_BEHIND    0x08u
#define OBJ_PALETTE   4u       /* the palette's shift in GbPpuLine.obj */
#define CPS_INCREMENT 0x80u
#define CPS_INDEX     0x3Fu

#define VBLANK_LINE   144u
#define VBLANK_POS    (VBLANK_LINE * GB_LINE_DOTS)
#define MODE2_DOT     4u       /* lines 1-143: mode 0 before, LY = LYC not compared */
#define MODE3_DOT     84u
#define MODE0_IRQ_DOTS 3u      /* mode 0's interrupt after mode 0 reads (mooneye's hblank tests) */
#define FETCH_DOTS    9u       /* mode 3's start to pixel 0, the fine scroll left out */
#define LY_ZERO_DOT   4u       /* line 153's LY becomes 0 here */
#define WINDOW_DOTS   6u
#define SPRITE_DOTS   6u
#define NO_WINDOW     256
#define WX_LAST       166u
#define NO_CMP        0x100u   /* LY = LYC not compared */
#define LCD_ON_DOT    4u       /* the LCD switched on: line 0 from its dot 4 */

static bool lcd_on(const GbPpu *p)
{
    return (p->reg[GB_LCDC] & GB_LCDC_ON) != 0;
}

/* The position in the frame at `now` (synced). */
static uint32_t position(const GbPpu *p, EmuTime now)
{
    return (uint32_t)((now - p->frame_at) % GB_FRAME_DOTS);
}

/* ---- A line's sprites and timing ------------------------------------------------ */

typedef struct Sprite {
    int     x;                 /* OAM's X - 8: its leftmost pixel */
    uint8_t row, tile, attr, index;
} Sprite;

/* The line's sprites, OAM's first 10 on it, by X (OAM's order among equal ones). */
static unsigned scan(const GbPpu *p, unsigned ly, Sprite *out)
{
    unsigned height = p->reg[GB_LCDC] & LCDC_TALL ? 16u : 8u, i, n = 0;
    for (i = 0; i < GB_SPRITES && n < GB_LINE_SPRITES; i++) {
        const uint8_t *s = p->oam + i * 4u;
        unsigned row = ly + 16u - s[0];
        unsigned k;
        if (row >= height) {
            continue;
        }
        for (k = n; k > 0 && out[k - 1u].x > (int)s[1] - 8; k--) {
            out[k] = out[k - 1u];
        }
        out[k].x = (int)s[1] - 8;
        out[k].row = (uint8_t)row;
        out[k].tile = s[2];
        out[k].attr = s[3];
        out[k].index = (uint8_t)i;
        n++;
    }
    return n;
}

/* A stall of `dots` before pixel `x`, kept in the pixels' order. */
static void add_stall(GbPpuLine *l, unsigned x, unsigned dots)
{
    unsigned k;
    for (k = l->stalls; k > 0 && l->stall_x[k - 1u] > x; k--) {
        l->stall_x[k] = l->stall_x[k - 1u];
        l->stall_dots[k] = l->stall_dots[k - 1u];
    }
    l->stall_x[k] = (uint8_t)x;
    l->stall_dots[k] = (uint8_t)dots;
    l->stalls++;
}

/* A sprite's stall (Pan Docs' rules): 6 dots, and up to 5 more waiting for the tile its
 * leftmost pixel `x` is on (the background's or the window's) to be fetched, if no sprite
 * before it waited on that tile. `seen` the tiles waited on (a bit each, the window's
 * from 33, the one off the left edge 0: X = 0 waits as on a tile's first pixel). */
static unsigned sprite_dots(const GbPpu *p, const GbPpuLine *l, int x, uint64_t *seen)
{
    unsigned pos, tile;
    if (l->window_x != NO_WINDOW && x >= l->window_x) {
        unsigned off = (unsigned)(x - l->window_x);
        pos = off & 7u;
        tile = 33u + (off >> 3);
    } else if (x == -8) {
        pos = 0;
        tile = 0;
    } else {
        unsigned off = (unsigned)(x + 8 + (int)(p->reg[GB_SCX] & 7u));
        pos = off & 7u;
        tile = 1u + (off >> 3);
    }
    if (*seen >> tile & 1u) {
        return SPRITE_DOTS;
    }
    *seen |= (uint64_t)1 << tile;
    return SPRITE_DOTS + (pos < 5u ? 5u - pos : 0u);
}

/* Where the window starts on line `ly` (NO_WINDOW: not there): WY reached (`hit`, or WY on
 * a line from `from` to `ly`), the window on and WX on the screen. */
static int window_x(const GbPpu *p, unsigned ly, bool hit, unsigned from)
{
    unsigned wy = p->reg[GB_WY];
    if (!(p->reg[GB_LCDC] & LCDC_WINDOW) || p->reg[GB_WX] > WX_LAST) {
        return NO_WINDOW;
    }
    if (!hit && !(wy >= from && wy <= ly)) {
        return NO_WINDOW;
    }
    return (int)p->reg[GB_WX] - 7;
}

/* Line `ly`'s timing from the state now, the line starting at `start`: `l`'s window,
 * stalls, first pixel and mode 3's end; its sprites in `sprites` (their count returned). */
static unsigned line_timing(const GbPpu *p, unsigned ly, EmuTime start, int win_x,
                            GbPpuLine *l, Sprite *sprites)
{
    unsigned n = scan(p, ly, sprites), i, total = 0;
    uint64_t seen = 0;
    l->stalls = 0;
    l->window_x = win_x;
    if (win_x != NO_WINDOW) {
        add_stall(l, win_x > 0 ? (unsigned)win_x : 0u, WINDOW_DOTS);
        total += WINDOW_DOTS;
    }
    if (p->reg[GB_LCDC] & LCDC_OBJ) {
        for (i = 0; i < n; i++) {
            unsigned dots;
            if (sprites[i].x >= (int)GB_SCREEN_W) {
                continue;
            }
            dots = sprite_dots(p, l, sprites[i].x, &seen);
            add_stall(l, sprites[i].x > 0 ? (unsigned)sprites[i].x : 0u, dots);
            total += dots;
        }
    }
    l->first = start + MODE3_DOT + FETCH_DOTS + (p->reg[GB_SCX] & 7u);
    l->end = l->first + GB_SCREEN_W + total;
    return n;
}

/* Mode 3's end (a dot of its line) for the line at `pos` (past the frame: the next
 * frame's). In VBlank, or a line before the last drawn: none (MODE3_DOT). */
static unsigned mode3_end(const GbPpu *p, uint64_t pos)
{
    unsigned line = (unsigned)(pos / GB_LINE_DOTS) % GB_LINES;
    bool next_frame = pos >= GB_FRAME_DOTS;
    GbPpuLine l;
    Sprite sprites[GB_LINE_SPRITES];
    if (line >= VBLANK_LINE || (!next_frame && line + 1u < p->next_line)) {
        return MODE3_DOT;
    }
    if (!next_frame && (line + 1u == p->next_line || (line == p->next_line && p->line_begun))) {
        return (unsigned)(p->line.end - (p->frame_at + (EmuTime)line * GB_LINE_DOTS));
    }
    line_timing(p, line, 0, next_frame ? window_x(p, line, false, 0)
                                       : window_x(p, line, p->wy_hit, p->next_line),
                &l, sprites);
    return (unsigned)l.end;
}

/* ---- Drawing -------------------------------------------------------------------- */

/* The sprite's palette: the Color's own (0-7), else OBP0 or OBP1 (0, 1). */
static unsigned obj_palette(const GbPpu *p, uint8_t attr)
{
    return p->cgb_mode ? attr & ATTR_PALETTE : (attr & ATTR_OBP1) != 0;
}

/* The line's sprites' pixels (OAM and VRAM are locked from here till mode 3's end): over
 * each other by X (`s`'s order), the Color's by OAM's. */
static void fetch_sprites(const GbPpu *p, GbPpuLine *l, Sprite *s, unsigned n)
{
    unsigned i, k;
    bool tall = (p->reg[GB_LCDC] & LCDC_TALL) != 0;
    memset(l->obj, 0, sizeof l->obj);
    if (p->color && !(p->opri & 1u)) {
        for (i = 1; i < n; i++) {
            Sprite one = s[i];
            for (k = i; k > 0 && s[k - 1u].index > one.index; k--) {
                s[k] = s[k - 1u];
            }
            s[k] = one;
        }
    }
    for (i = 0; i < n; i++) {
        unsigned row = s[i].attr & ATTR_YFLIP ? (tall ? 15u : 7u) - s[i].row : s[i].row;
        unsigned tile = tall ? s[i].tile & 0xFEu : s[i].tile;
        unsigned bank = p->cgb_mode && (s[i].attr & ATTR_BANK) ? GB_VRAM_BANK : 0u;
        const uint8_t *data = p->vram + bank + tile * 16u + row * 2u;
        uint8_t flags = (uint8_t)(obj_palette(p, s[i].attr) << OBJ_PALETTE |
                                  (s[i].attr & ATTR_BEHIND ? OBJ_BEHIND : 0u));
        for (k = 0; k < 8u; k++) {
            int x = s[i].x + (int)k;
            unsigned bit = s[i].attr & ATTR_XFLIP ? k : 7u - k;
            unsigned color = (data[0] >> bit & 1u) | (data[1] >> bit & 1u) << 1;
            if (x < 0 || x >= (int)GB_SCREEN_W || color == 0 || l->obj[x] != 0) {
                continue;
            }
            l->obj[x] = (uint8_t)(color | flags);
        }
    }
}

/* Line next_line's mode 3 started (the line at `start`): its timing, its sprites. */
static void begin_line(GbPpu *p, EmuTime start)
{
    Sprite sprites[GB_LINE_SPRITES];
    unsigned ly = p->next_line, n;
    if (ly == p->reg[GB_WY]) {
        p->wy_hit = true;
    }
    n = line_timing(p, ly, start, window_x(p, ly, p->wy_hit, ly), &p->line, sprites);
    fetch_sprites(p, &p->line, sprites, n);
    p->line.drawn = 0;
    p->line.window_drawn = false;
    p->line_begun = true;
}

/* The line's pixels pushed before `now`: pixel x at `first` + x and the stalls before it
 * and at it. */
static unsigned pushed(const GbPpuLine *l, EmuTime now)
{
    EmuTime at = l->first;
    unsigned x = 0, s;
    if (now >= l->end) {
        return GB_SCREEN_W;
    }
    for (s = 0; s <= l->stalls; s++) {
        unsigned upto = s < l->stalls ? l->stall_x[s] : GB_SCREEN_W;
        if (now <= at + x) {
            return x;
        }
        if (now < at + upto) {
            return (unsigned)(now - at);
        }
        x = upto;
        if (s < l->stalls) {
            at += l->stall_dots[s];
        }
    }
    return GB_SCREEN_W;
}

/* The background's or the window's color (0-3) at (`col`, `row`) of the tile map at
 * `map`; the Color's tile attributes in `*attr` (0 in the DMG's modes). */
static unsigned tile_color(const GbPpu *p, unsigned map, unsigned col, unsigned row,
                           unsigned *attr)
{
    unsigned at = map + (row >> 3) * 32u + (col >> 3);
    unsigned tile = p->vram[at], a = p->cgb_mode ? p->vram[GB_VRAM_BANK + at] : 0u;
    unsigned base = p->reg[GB_LCDC] & LCDC_TILES ? tile * 16u
                                                 : (unsigned)(0x1000 + (int8_t)tile * 16);
    const uint8_t *data;
    unsigned bit;
    if (a & ATTR_YFLIP) {
        row = 7u - (row & 7u);
    }
    data = p->vram + (a & ATTR_BANK ? GB_VRAM_BANK : 0u) + base + (row & 7u) * 2u;
    bit = a & ATTR_XFLIP ? col & 7u : 7u - (col & 7u);
    *attr = a;
    return (data[0] >> bit & 1u) | (data[1] >> bit & 1u) << 1;
}

/* Color `color` of palette `palette` of the Color's palette RAM `which` (0 the background's). */
static uint16_t cram_color(const GbPpu *p, unsigned which, unsigned palette, unsigned color)
{
    const uint8_t *c = p->cram[which] + palette * 8u + color * 2u;
    return (uint16_t)((c[0] | c[1] << 8) & 0x7FFFu);
}

/* A pixel's output: its background's or window's color (0-3, the map's attributes `attr`) or
 * the sprite's `o` over it, as the model and its mode have them. */
static uint16_t pixel(const GbPpu *p, unsigned lcdc, unsigned color, unsigned attr, unsigned o)
{
    unsigned palette = o >> OBJ_PALETTE & 7u, shade;
    bool obj = (o & 3u) && (lcdc & LCDC_OBJ);
    if (obj && color != 0) {
        bool behind = (o & OBJ_BEHIND) != 0;
        obj = p->cgb_mode ? !(lcdc & LCDC_BG) || !(behind || (attr & ATTR_BEHIND)) : !behind;
    }
    if (p->cgb_mode) {
        return obj ? cram_color(p, 1, palette, o & 3u)
                   : cram_color(p, 0, attr & ATTR_PALETTE, color);
    }
    shade = obj ? p->reg[palette ? GB_OBP1 : GB_OBP0] >> ((o & 3u) * 2u) & 3u
                : p->reg[GB_BGP] >> (color * 2u) & 3u;
    if (!p->color) {
        return (uint16_t)shade;
    }
    return obj ? cram_color(p, 1, palette, shade) : cram_color(p, 0, 0, shade);
}

/* Pixels `from` to `to` of line next_line with the registers now. */
static void draw(GbPpu *p, unsigned from, unsigned to)
{
    GbPpuLine *l = &p->line;
    uint16_t *row = p->screen[p->shown ^ 1u][p->next_line];
    unsigned lcdc = p->reg[GB_LCDC], x, scx = p->reg[GB_SCX];
    bool bg = (lcdc & LCDC_BG) || p->cgb_mode;
    unsigned by = (p->next_line + p->reg[GB_SCY]) & 0xFFu;
    unsigned bg_map = lcdc & LCDC_BG_MAP ? 0x1C00u : 0x1800u;
    unsigned win_map = lcdc & LCDC_WIN_MAP ? 0x1C00u : 0x1800u;
    int wx = lcdc & LCDC_WINDOW ? l->window_x : NO_WINDOW;
    for (x = from; x < to; x++) {
        unsigned color = 0, attr = 0;
        if ((int)x >= wx) {
            l->window_drawn = true;
            if (bg) {
                color = tile_color(p, win_map, (unsigned)((int)x - wx), p->window_line, &attr);
            }
        } else if (bg) {
            color = tile_color(p, bg_map, (x + scx) & 0xFFu, by, &attr);
        }
        row[x] = pixel(p, lcdc, color, attr, l->obj[x]);
    }
    l->drawn = to;
}

/* Picture `which` white (the LCD's off: shade 0, the Color's 7FFFh). */
static void whiten(GbPpu *p, unsigned which)
{
    uint16_t white = p->color ? 0x7FFFu : 0u;
    unsigned i;
    uint16_t *s = &p->screen[which][0][0];
    for (i = 0; i < GB_SCREEN_W * GB_SCREEN_H; i++) {
        s[i] = white;
    }
}

/* ---- Time ----------------------------------------------------------------------- */

/* The frame's start: line 0 at `start`. */
static void start_frame(GbPpu *p, EmuTime start, bool first)
{
    p->frame_at = start;
    p->first_frame = first;
    p->next_line = 0;
    p->line_begun = false;
    p->wy_hit = false;
    p->window_line = 0;
}

void gb_ppu_sync(GbPpu *p, EmuTime now)
{
    if (!lcd_on(p) || now < p->frame_at) {
        return;
    }
    for (;;) {
        if (p->next_line < GB_SCREEN_H) {
            EmuTime start = p->frame_at + (EmuTime)p->next_line * GB_LINE_DOTS;
            unsigned upto;
            if (!p->line_begun) {
                if (now <= start + MODE3_DOT) {
                    return;
                }
                begin_line(p, start);
            }
            upto = pushed(&p->line, now);
            if (upto > p->line.drawn) {
                draw(p, p->line.drawn, upto);
            }
            if (upto < GB_SCREEN_W) {
                return;
            }
            p->window_line += p->line.window_drawn;
            p->next_line++;
            p->line_begun = false;
            continue;
        }
        if (p->next_line == GB_SCREEN_H) {
            if (now < p->frame_at + VBLANK_POS) {
                return;
            }
            if (p->first_frame) {                /* the LCD's first frame is not shown */
                whiten(p, p->shown ^ 1u);
            }
            p->shown ^= 1u;
            p->pictures++;
            p->picture_at = p->frame_at + VBLANK_POS;
            p->next_line++;
        }
        if (now < p->frame_at + GB_FRAME_DOTS) {
            return;
        }
        start_frame(p, p->frame_at + GB_FRAME_DOTS, false);
    }
}

static unsigned ly_at(uint32_t pos)
{
    unsigned line = pos / GB_LINE_DOTS;
    return line == GB_LINES - 1u && pos % GB_LINE_DOTS >= LY_ZERO_DOT ? 0u : line;
}

/* The LY that LY = LYC compares (NO_CMP: none): a line's from its dot 4; line 153's 153
 * for dots 4-7, none for 8-11, then 0; line 0's all through. */
static unsigned cmp_at(uint32_t pos)
{
    unsigned line = pos / GB_LINE_DOTS, dot = pos % GB_LINE_DOTS;
    if (line == 0) {
        return 0;
    }
    if (dot < MODE2_DOT) {
        return NO_CMP;
    }
    if (line == GB_LINES - 1u) {
        return dot < 8u ? line : dot < 12u ? NO_CMP : 0u;
    }
    return line;
}

/* The mode at `pos` (`m3_end` its line's mode 3's end, used from dot 84). */
static unsigned mode_at(const GbPpu *p, uint64_t pos, unsigned m3_end)
{
    unsigned line = (unsigned)(pos / GB_LINE_DOTS) % GB_LINES;
    unsigned dot = (unsigned)(pos % GB_LINE_DOTS);
    if (line >= VBLANK_LINE) {
        return line == VBLANK_LINE && dot < MODE2_DOT ? 0u : 1u;
    }
    if (dot < MODE2_DOT) {
        return 0;
    }
    if (dot < MODE3_DOT) {
        return line == 0 && p->first_frame && pos < GB_FRAME_DOTS ? 0u : 2u;
    }
    return dot < m3_end ? 3u : 0u;
}

/* Mode 2's source as VBlank starts: line 144's 4 dots from 4 (a machine cycle earlier on the
 * Color: mooneye's vblank_stat_intr). */
static const uint8_t VBLANK_M2_DOT[2] = { 4, 0 };

/* STAT's line (`m3_end` mode 3's end as the CPU reads it; mode 0's source rises 3 dots
 * later); mode 2's source also as VBlank starts. */
static bool level_at(const GbPpu *p, uint64_t pos, unsigned m3_end)
{
    static const uint8_t MODE_SOURCE[4] = { STAT_MODE0, STAT_MODE1, STAT_MODE2, 0 };
    uint32_t m2_at = VBLANK_POS + VBLANK_M2_DOT[p->color];
    uint8_t stat = p->reg[GB_STAT];
    uint32_t frame_pos = (uint32_t)(pos % GB_FRAME_DOTS);
    unsigned sources = MODE_SOURCE[mode_at(p, pos, m3_end + MODE0_IRQ_DOTS)];
    if (frame_pos >= m2_at && frame_pos < m2_at + 4u) {
        sources |= STAT_MODE2;
    }
    return ((stat & STAT_LYC) && cmp_at(frame_pos) == p->reg[GB_LYC]) || (stat & sources) != 0;
}

/* The next boundary after `pos`: the line's dots 4, 8, 12, 84, mode 0's interrupt (`m3_end`
 * and the delay), the next line (its dot 0). */
static uint64_t next_boundary(uint64_t pos, unsigned m3_end)
{
    static const unsigned DOTS[] = { MODE2_DOT, 8u, 12u, MODE3_DOT };
    unsigned dot = (unsigned)(pos % GB_LINE_DOTS), i;
    uint64_t base = pos - dot;
    for (i = 0; i < CORE_ARRAY_COUNT(DOTS); i++) {
        if (dot < DOTS[i]) {
            return base + DOTS[i];
        }
    }
    m3_end += MODE0_IRQ_DOTS;
    return base + (dot < m3_end ? m3_end : GB_LINE_DOTS);
}

/* Mode 3's end at `pos` where it matters: from dot 84. */
static unsigned end_at(const GbPpu *p, uint64_t pos)
{
    return pos % GB_LINE_DOTS >= MODE3_DOT ? mode3_end(p, pos) : MODE3_DOT;
}

/* ---- API ------------------------------------------------------------------------ */

void gb_ppu_init(GbPpu *p, const uint8_t *vram, const uint8_t *oam)
{
    memset(p, 0, sizeof *p);
    p->vram = vram;
    p->oam = oam;
}

void gb_ppu_power_on(GbPpu *p, uint8_t lcdc, uint32_t position_, EmuTime now)
{
    memset(p->reg, 0, sizeof p->reg);
    p->reg[GB_LCDC] = lcdc;
    start_frame(p, now - position_, false);
    p->next_line = position_ / GB_LINE_DOTS;            /* the lines before: not drawn */
    if (p->next_line >= GB_SCREEN_H) {
        p->next_line = GB_SCREEN_H + 1u;                 /* nor the picture counted */
    }
    p->equal_off = false;
    p->opri = 0;
    memset(p->cps, 0, sizeof p->cps);
    memset(p->cram, 0, sizeof p->cram);
    p->pictures = 0;
    p->picture_at = 0;
    p->shown = 0;
    whiten(p, 0);
    whiten(p, 1);
}

uint8_t gb_ppu_read(GbPpu *p, unsigned reg, EmuTime now)
{
    uint32_t pos;
    unsigned ly = 0, mode = 0;
    bool equal = p->equal_off;
    gb_ppu_sync(p, now);
    if (lcd_on(p)) {
        pos = position(p, now);
        ly = ly_at(pos);
        equal = cmp_at(pos) == p->reg[GB_LYC];
        mode = mode_at(p, pos, end_at(p, pos));
    }
    switch (reg) {
    case GB_STAT:
        return (uint8_t)(0x80u | (p->reg[GB_STAT] & STAT_INTS) | (equal ? STAT_EQUAL : 0u) |
                         mode);
    case GB_LY:
        return (uint8_t)ly;
    default:
        return p->reg[reg];
    }
}

void gb_ppu_write(GbPpu *p, unsigned reg, uint8_t value, EmuTime now)
{
    bool was_on;
    gb_ppu_sync(p, now);
    was_on = lcd_on(p);
    if (was_on) {
        p->equal_off = cmp_at(position(p, now)) == p->reg[GB_LYC];
    }
    switch (reg) {
    case GB_STAT:
        p->reg[GB_STAT] = (uint8_t)(value & STAT_INTS);
        break;
    case GB_LY:
        break;
    default:
        p->reg[reg] = value;
        break;
    }
    if (!was_on && lcd_on(p)) {
        start_frame(p, now - LCD_ON_DOT, true);
    } else if (was_on && !lcd_on(p)) {
        whiten(p, p->shown);
        p->pictures++;
        p->picture_at = now;
    }
}

/* Where the CPU is locked out of a line's VRAM or OAM till mode 3's end: from `from`, but
 * for `gap` dots at `gap_at` (as the chip's reads and writes meet the PPU's). */
typedef struct Lock {
    uint8_t from, gap_at, gap;
} Lock;

/* VRAM's, OAM's, reads' and writes', on lines 0-143 and on line 0 when the LCD is switched
 * on (no mode 2). */
static const Lock LOCKS[2][2][2] = {
    { { { 80, 0, 0 }, { 84, 0, 0 } }, { { 84, 0, 0 }, { 84, 0, 0 } } },   /* VRAM */
    { { { 0, 0, 0 }, { 4, 80, 4 } }, { { 84, 0, 0 }, { 84, 0, 0 } } },   /* OAM */
};

static bool locked(GbPpu *p, unsigned which, bool write, EmuTime now)
{
    const Lock *lock;
    uint32_t pos;
    unsigned dot;
    gb_ppu_sync(p, now);
    if (!lcd_on(p)) {
        return false;
    }
    pos = position(p, now);
    dot = pos % GB_LINE_DOTS;
    lock = &LOCKS[which][pos < GB_LINE_DOTS && p->first_frame][write];
    if (pos >= VBLANK_POS || dot < lock->from ||
        (dot >= lock->gap_at && dot < (unsigned)lock->gap_at + lock->gap)) {
        return false;
    }
    return dot < mode3_end(p, pos);
}

bool gb_ppu_vram_locked(GbPpu *p, bool write, EmuTime now)
{
    return locked(p, 0, write, now);
}

bool gb_ppu_oam_locked(GbPpu *p, bool write, EmuTime now)
{
    return locked(p, 1, write, now);
}

void gb_ppu_set_color(GbPpu *p, bool color, bool cgb_mode, EmuTime now)
{
    gb_ppu_sync(p, now);
    p->color = color;
    p->cgb_mode = cgb_mode;
}

uint8_t gb_ppu_read_color(GbPpu *p, unsigned reg, EmuTime now)
{
    unsigned which = reg >> 1, index = p->cps[which] & CPS_INDEX;
    if (!(reg & 1u)) {
        return (uint8_t)(p->cps[which] | 0x40u);
    }
    return locked(p, 0, false, now) ? 0xFFu : p->cram[which][index];
}

void gb_ppu_write_color(GbPpu *p, unsigned reg, uint8_t value, EmuTime now)
{
    unsigned which = reg >> 1, cps = p->cps[which];
    if (!(reg & 1u)) {
        p->cps[which] = (uint8_t)(value & (CPS_INCREMENT | CPS_INDEX));
        return;
    }
    if (!locked(p, 0, true, now)) {               /* syncs: the pixels before keep the old */
        p->cram[which][cps & CPS_INDEX] = value;
    }
    if (cps & CPS_INCREMENT) {
        p->cps[which] = (uint8_t)((cps & CPS_INCREMENT) | ((cps + 1u) & CPS_INDEX));
    }
}

bool gb_ppu_stat_line(GbPpu *p, EmuTime now)
{
    uint32_t pos;
    gb_ppu_sync(p, now);
    if (!lcd_on(p)) {
        return (p->reg[GB_STAT] & STAT_LYC) && p->equal_off;
    }
    pos = position(p, now);
    return level_at(p, pos, pos % GB_LINE_DOTS >= MODE3_DOT ? mode3_end(p, pos) : MODE3_DOT);
}

EmuTime gb_ppu_hblank_at(GbPpu *p, EmuTime after)
{
    uint64_t pos, line, last;
    EmuTime base;
    if (!lcd_on(p)) {
        return EMU_TIME_NEVER;
    }
    gb_ppu_sync(p, after);
    pos = position(p, after);
    base = after - pos;
    last = pos / GB_LINE_DOTS + GB_LINES;
    for (line = pos / GB_LINE_DOTS; line <= last; line++) {
        EmuTime at;
        if (line % GB_LINES >= VBLANK_LINE) {
            continue;
        }
        at = base + line * GB_LINE_DOTS + mode3_end(p, line * GB_LINE_DOTS + MODE3_DOT);
        if (at > after) {
            return at;
        }
    }
    return EMU_TIME_NEVER;
}

EmuTime gb_ppu_vblank_at(GbPpu *p, EmuTime after)
{
    EmuTime vblank;
    if (!lcd_on(p)) {
        return EMU_TIME_NEVER;
    }
    gb_ppu_sync(p, after);
    vblank = p->frame_at + VBLANK_POS + MODE2_DOT;
    return vblank > after ? vblank : vblank + GB_FRAME_DOTS;
}

EmuTime gb_ppu_stat_at(GbPpu *p, EmuTime after)
{
    uint64_t pos, end;
    unsigned m3;
    bool level, all = (p->reg[GB_STAT] & STAT_MODE0) != 0;
    if (!lcd_on(p) || (p->reg[GB_STAT] & STAT_INTS) == 0) {
        return EMU_TIME_NEVER;
    }
    gb_ppu_sync(p, after);
    pos = position(p, after);
    end = pos + GB_FRAME_DOTS + GB_LINE_DOTS;
    m3 = all ? mode3_end(p, pos) : MODE3_DOT + GB_MODE3_DOTS;   /* mode 0's start: if it counts */
    level = level_at(p, pos, m3);
    while (pos < end) {
        uint64_t at = next_boundary(pos, m3);
        bool next;
        if (at / GB_LINE_DOTS != pos / GB_LINE_DOTS) {
            m3 = all ? mode3_end(p, at) : MODE3_DOT + GB_MODE3_DOTS;
        }
        next = level_at(p, at, m3);
        if (next && !level) {
            return p->frame_at + at;
        }
        level = next;
        pos = at;
    }
    return EMU_TIME_NEVER;
}
