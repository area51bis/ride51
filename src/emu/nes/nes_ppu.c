/*
 * emu/nes/nes_ppu.c - The PPU (see nes_ppu.h).
 */
#include "emu/nes/nes_ppu_internal.h"

#include <string.h>

#define SPRITE_PATTERN 4u        /* a sprite's pattern fetched 4 dots on (after NT and AT) */
#define CLEAR_UNITS   339u       /* not rendering then: the units' counters cleared */
#define DECAY_FRAMES  36u        /* about 600 ms: an open bus bit not refreshed with 1 decays */
#define DATA_BUSY     6u         /* dots after a PPUDATA read that ignore another (Mesen's) */
#define FLAGS_LATE    15u        /* 8ths of a dot: a 2002h read's sprite flags after its
                                  * VBlank's, as M2 falls (rev. G: 15/24 of a CPU cycle) */

#define BYTES_01   0x0101010101010101ull
#define BYTES_03   0x0303030303030303ull
#define BYTES_1F   0x1F1F1F1F1F1F1F1Full
#define BYTES_7F   0x7F7F7F7F7F7F7F7Full
#define BYTES_80   0x8080808080808080ull

/* name, lines, vertical blank line, odd skip, PAL, emphasis swapped, hue, OAM's refresh. */
const NesPpuChip nes_ppu_2c02 = { "2C02", 262, 241, true, false, false, 0.0, 0, 0 };
const NesPpuChip nes_ppu_2c07 = { "2C07", 312, 241, false, true, true, -15.0, 265, 311 };
const NesPpuChip nes_ppu_ua6538 = { "UA6538", 312, 291, false, true, true, -15.0, 0, 0 };

/* The palette at power on (blargg's power_up_palette, from a NES). */
static const uint8_t POWER_PALETTE[32] = {
    0x09, 0x01, 0x00, 0x01, 0x00, 0x02, 0x02, 0x0D, 0x08, 0x10, 0x08, 0x24, 0x00, 0x00, 0x04, 0x2C,
    0x09, 0x01, 0x34, 0x03, 0x00, 0x04, 0x00, 0x14, 0x08, 0x3A, 0x00, 0x02, 0x00, 0x20, 0x2C, 0x08,
};

static const uint8_t NO_CHR[0x400] = { 0 };

/* ---- Memory -------------------------------------------------------------------- */

#define palette_index nes_ppu_palette_index
#define chr_read      nes_ppu_chr_read

static uint8_t memory_read(const NesPpu *p, uint16_t address)
{
    address &= 0x3FFFu;
    return address < 0x3F00u ? nes_ppu_vram_read(p, address) : p->palette[palette_index(address)];
}

/* A palette entry's color: greyscale and emphasis applied. */
uint16_t nes_ppu_color_of(const NesPpu *p, uint8_t entry)
{
    unsigned m = p->mask, emphasis = m >> 5;
    if (p->chip->swap_emphasis) {
        emphasis = ((m >> 6) & 1u) | ((m >> 4) & 2u) | ((m >> 5) & 4u);
    }
    return (uint16_t)((entry & ((m & NES_MASK_GREY) ? 0x30u : 0x3Fu)) | emphasis << 6);
}

/* The colors by palette index (an index 0 of a palette the backdrop). */
void nes_ppu_update_colors(NesPpu *p)
{
    unsigned i;
    for (i = 0; i < 32; i++) {
        p->colors[i] = nes_ppu_color_of(p, p->palette[(i & 3u) ? i : 0u]);
    }
}

uint16_t nes_ppu_blank_color(const NesPpu *p)
{
    return (p->v & 0x3F00u) == 0x3F00u
               ? nes_ppu_color_of(p, p->palette[palette_index(p->v)])
               : p->colors[0];
}

void nes_ppu_palette_write(NesPpu *p, uint16_t address, uint8_t value)
{
    unsigned i = palette_index(address);
    p->palette[i] = value & 0x3Fu;
    if ((i & 3u) == 0) {
        p->palette[i | 0x10u] = value & 0x3Fu;
    }
    nes_ppu_update_colors(p);
}

void nes_ppu_vram_write(NesPpu *p, uint16_t address, uint8_t value)
{
    address &= 0x3FFFu;
    if (address < 0x2000u) {
        uint8_t *page = p->chr_write[address >> 10];
        if (page != NULL) {
            page[address & 0x3FFu] = value;
        }
    } else {
        uint8_t *page = p->nt_write[(address >> 10) & 3u];
        if (page != NULL) {
            page[address & 0x3FFu] = value;
        }
    }
}

static void memory_write(NesPpu *p, uint16_t address, uint8_t value)
{
    if ((address & 0x3F00u) == 0x3F00u) {
        nes_ppu_palette_write(p, address, value);
    } else {
        nes_ppu_vram_write(p, address, value);
    }
}

uint8_t nes_ppu_peek_memory(const NesPpu *p, uint16_t address)
{
    return memory_read(p, address);
}

void nes_ppu_poke_memory(NesPpu *p, uint16_t address, uint8_t value)
{
    memory_write(p, address, value);
}

/* An attribute byte's bits 2-4 are not there (they read 0). */
void nes_ppu_poke_oam(NesPpu *p, uint8_t index, uint8_t value)
{
    p->oam[index] = (index & 3u) == 2u ? value & 0xE3u : value;
    p->in_range_valid = false;
}

/* ---- v's increments ----------------------------------------------------------- */

#define inc_x nes_ppu_inc_x
#define inc_y nes_ppu_inc_y

void nes_ppu_inc_y(NesPpu *p)
{
    unsigned y;
    if ((p->v & V_FINE_Y) != V_FINE_Y) {
        p->v = (uint16_t)(p->v + 0x1000u);
        return;
    }
    p->v &= (uint16_t)~V_FINE_Y;
    y = (p->v & V_COARSE_Y) >> 5;
    if (y == 29) {
        y = 0;
        p->v ^= V_NT_Y;
    } else if (y == 31) {
        y = 0;
    } else {
        y++;
    }
    p->v = (uint16_t)((p->v & ~V_COARSE_Y) | (y << 5));
}

/* ---- The background ------------------------------------------------------------ */

static uint64_t spread(uint8_t bits)
{
    uint8_t bytes[8];
    uint64_t value;
    unsigned i;
    for (i = 0; i < 8; i++) {
        bytes[i] = (uint8_t)((bits >> (7u - i)) & 1u);   /* a pattern's bit 7 is its left pixel */
    }
    memcpy(&value, bytes, sizeof value);
    return value;
}

/* A tile's row of pixels from its two pattern bytes: a byte each, left first, the
 * palette's index (the attribute in bits 2-3, also on the transparent ones, color 0, that
 * the colors give as the backdrop: the shift registers' as the exact path takes them). */
CORE_FORCE_INLINE uint64_t tile_pixels(const NesPpu *p, unsigned lo, unsigned hi, unsigned attr)
{
    return p->spread[lo] | p->spread[hi] << 1 | BYTES_01 * (attr << 2);
}

/* A tile's steps one at a time, for a group of dots a span splits (fetch_whole does whole
 * ones). */
CORE_FORCE_INLINE void fetch_nt(NesPpu *p)
{
    p->tile = p->nt[(p->v >> 10) & 3u][p->v & 0x3FFu];
    if (p->ex_ram != NULL) {
        p->ex_byte = p->ex_ram[p->v & 0x3FFu];
    }
}

CORE_FORCE_INLINE void fetch_attr(NesPpu *p)
{
    unsigned v = p->v;
    uint8_t a = p->nt[(v >> 10) & 3u][0x3C0u | ((v >> 4) & 0x38u) | ((v >> 2) & 7u)];
    p->attr = p->ex_ram != NULL ? (uint8_t)(p->ex_byte >> 6)
                                : (uint8_t)((a >> (((v >> 4) & 4u) | (v & 2u))) & 3u);
}

CORE_FORCE_INLINE unsigned tile_address(const NesPpu *p)
{
    return (unsigned)(p->ctrl & NES_CTRL_TILES) << 8 | (unsigned)p->tile << 4 | p->v >> 12;
}

/* A background pattern byte: from the extended attribute's 4 KB if there are such. */
CORE_FORCE_INLINE uint8_t bg_read(const NesPpu *p, unsigned address)
{
    return p->ex_ram != NULL ? nes_ppu_ex_read(p, address) : chr_read(p, address);
}

CORE_FORCE_INLINE void fetch_lo(NesPpu *p)
{
    p->pat_lo = bg_read(p, tile_address(p));
}

/* The high pattern byte: the tile's pixels into `slot`, coarse X incremented. */
CORE_FORCE_INLINE void fetch_hi(NesPpu *p, unsigned slot)
{
    unsigned address = tile_address(p) + 8u;
    uint64_t px = tile_pixels(p, p->pat_lo, bg_read(p, address), p->attr);
    memcpy(p->bg + slot * 8u, &px, sizeof px);
    nes_ppu_latch_read(p, address);
    inc_x(p);
}

/* `count` whole tiles into slots from `slot`: fetch_tile's steps, with what stays the same
 * along the row (the nametable until coarse X wraps, its row, fine Y) and the pointers in
 * locals (the pixels' byte stores would make the compiler reload them). */
static void fetch_whole(NesPpu *p, unsigned slot, unsigned count)
{
    const uint8_t *chr[8], *names, *attrs;
    uint8_t *bg = p->bg + slot * 8u;
    unsigned v = p->v, x = v & V_COARSE_X, i;
    unsigned base = (unsigned)(p->ctrl & NES_CTRL_TILES) << 8 | v >> 12;
    unsigned attr_row = 0x3C0u | ((v >> 4) & 0x38u), attr_y = (v >> 4) & 4u;
    unsigned tile = p->tile, attr = p->attr, lo = p->pat_lo;
    memcpy((void *)chr, p->chr, sizeof chr);   /* (void *): MSVC's C4090 */
    names = p->nt[(v >> 10) & 3u];
    attrs = names + attr_row;
    names += v & V_COARSE_Y;
    for (i = 0; i < count; i++, bg += 8) {
        const uint8_t *page;
        unsigned address;
        uint64_t px;
        tile = names[x];
        attr = (attrs[x >> 2] >> (attr_y | (x & 2u))) & 3u;
        address = base | tile << 4;
        page = chr[address >> 10] + (address & 0x3FFu);
        lo = page[0];
        px = tile_pixels(p, lo, page[8], attr);
        memcpy(bg, &px, sizeof px);
        if (++x == 32u) {   /* coarse X wraps into the next nametable */
            x = 0;
            v ^= V_NT_X;
            names = p->nt[(v >> 10) & 3u];
            attrs = names + attr_row;
            names += v & V_COARSE_Y;
        }
    }
    p->v = (uint16_t)((v & ~V_COARSE_X) | x);
    p->tile = (uint8_t)tile;
    p->attr = (uint8_t)attr;
    p->pat_lo = (uint8_t)lo;
}

/* The tile fetched in dots [start, start + 8) into `slot`: its steps in [from, to) (the
 * nametable at start + 1, the attribute at + 3, the pattern bytes at + 5 and + 7). */
static void fetch_tile(NesPpu *p, unsigned start, unsigned slot, unsigned from, unsigned to)
{
    if (from <= start && start + 8u <= to) {
        fetch_nt(p);
        fetch_attr(p);
        fetch_lo(p);
        fetch_hi(p, slot);
        return;
    }
    if (from <= start + 1u && start + 1u < to) {
        fetch_nt(p);
    }
    if (from <= start + 3u && start + 3u < to) {
        fetch_attr(p);
    }
    if (from <= start + 5u && start + 5u < to) {
        fetch_lo(p);
    }
    if (from <= start + 7u && start + 7u < to) {
        fetch_hi(p, slot);
    }
}

/* Whether tiles may go whole (fetch_whole): their pages as mapped, the same for all. */
CORE_FORCE_INLINE bool whole(const NesPpu *p)
{
    return !p->latched && p->ex_ram == NULL;
}

/* The line's tiles fetched in dots [from, to) of 1-256: tile k at 8k + 1, into slot k + 2. */
static void fetch_tiles(NesPpu *p, unsigned from, unsigned to)
{
    unsigned start = from <= 1u ? 1u : ((from - 1u) & ~7u) + 1u, end = to < 257u ? to : 257u;
    if (start < from && start < end) {
        fetch_tile(p, start, (start >> 3) + 2u, from, to);
        start += 8u;
    }
    if (start + 8u <= end && whole(p)) {
        unsigned count = (end - start) >> 3;
        fetch_whole(p, (start >> 3) + 2u, count);
        start += count * 8u;
    }
    for (; start + 8u <= end; start += 8u) {   /* a tile may change the pages, or its own */
        fetch_tile(p, start, (start >> 3) + 2u, from, to);
    }
    if (start < end) {
        fetch_tile(p, start, (start >> 3) + 2u, from, to);
    }
}

/* ---- Sprites -------------------------------------------------------------------- */

#define sprite_height nes_ppu_sprite_height

/* The index of x's lowest 1 (x not 0): de Bruijn's sequence. */
static unsigned lowest_bit(uint64_t x)
{
    static const uint8_t INDEX[64] = {
        0,  1,  2,  53, 3,  7,  54, 27, 4,  38, 41, 8,  34, 55, 48, 28,
        62, 5,  39, 46, 44, 42, 22, 9,  24, 35, 59, 56, 49, 18, 29, 11,
        63, 52, 6,  26, 37, 40, 33, 47, 61, 45, 43, 21, 23, 58, 17, 10,
        51, 25, 36, 32, 60, 20, 57, 16, 50, 31, 19, 15, 30, 14, 13, 12,
    };
    return INDEX[((x & (0u - x)) * 0x022FDD63CC95386Dull) >> 58];
}

/* Each line's sprites in range, from OAM's Ys. */
static void build_in_range(NesPpu *p)
{
    unsigned h = sprite_height(p), n, line;
    memset(p->in_range, 0, sizeof p->in_range);
    for (n = 0; n < 64; n++) {
        unsigned y = p->oam[n * 4u], end = y + h < VISIBLE_LINES ? y + h : VISIBLE_LINES;
        for (line = y; line < end; line++) {
            p->in_range[line] |= (uint64_t)1u << n;
        }
    }
    p->in_range_valid = true;
}

/* The line's sprites for the next line, from OAM into the secondary OAM (as from dot 65,
 * OAMADDR 0: the exact path takes the others): cleared to FFh, the first 8 in range copied,
 * the Ys of those out of range written where the next would go (the last one stays: sprite
 * 63's) until 8 are found; then the chip's search for a ninth, whose byte index also moves on
 * each sprite out of range, sets the overflow flag at its dot. */
static void evaluate(NesPpu *p)
{
    unsigned h = sprite_height(p), line = p->line, n, m = 0, count = 0, dot;
    uint64_t found;
    if (!p->in_range_valid) {
        build_in_range(p);
    }
    found = p->in_range[line];
    p->zero_next = (found & 1u) != 0;
    p->overflow_dot = 0;
    memset(p->sec, 0xFF, sizeof p->sec);
    for (n = 64; found != 0 && count < 8; count++) {
        n = lowest_bit(found);
        memcpy(p->sec + count * 4u, p->oam + n * 4u, 4);
        found &= found - 1u;
    }
    if (count < 8) {
        if (n != 63) {
            p->sec[count * 4u] = p->oam[63 * 4];
        }
        return;
    }
    dot = EVALUATE_DOT + 2u * (n + 1u) + 6u * 8u;   /* 2 dots a sprite, 8 one in range */
    for (n++; n < 64; n++) {
        if ((unsigned)(line - p->oam[n * 4u + m]) < h) {
            p->overflow_dot = (uint16_t)dot;
            break;
        }
        m = (m + 1u) & 3u;   /* the hardware's bug */
        dot += 2;
    }
}

/* A unit's pixels at its X on line pixels `line`, behind those of the units before it. */
static void put_unit(NesPpu *p, unsigned which, unsigned i)
{
    const NesPpuSprite *u = &p->unit[i];
    uint8_t *line = p->spr[which] + u->counter, flags;
    uint64_t px = tile_pixels(p, u->lo, u->hi, 0), under, put;
    if ((u->lo | u->hi) == 0) {
        return;
    }
    flags = (uint8_t)(0x10u | (u->attr & 3u) << 2 | ((u->attr & 0x20u) ? NES_SPR_BEHIND : 0u) |
                      (i == 0 && p->zero_cur ? NES_SPR_ZERO : 0u));
    /* Its opaque pixels where the line has none yet (past 255: the row's slack). */
    memcpy(&under, line, sizeof under);
    put = (px + BYTES_7F) & ~((under + BYTES_7F) | under) & BYTES_80;
    if (put != 0) {
        uint64_t m = (put >> 7) * 0xFFu;
        under = (under & ~m) | ((px | flags * BYTES_01) & m);
        memcpy(line, &under, sizeof under);
        p->spr_any[which] = true;
    }
}

void nes_ppu_unit_pixels(NesPpu *p, unsigned which)
{
    unsigned i;
    memset(p->spr[which], 0, sizeof p->spr[which]);
    p->spr_any[which] = false;
    for (i = 0; i < 8; i++) {
        put_unit(p, which, i);
    }
}

/* A sprite's pattern address (its low plane) at `row` of its height: flipped, a tall one's
 * second tile below 8. */
CORE_FORCE_INLINE unsigned sprite_address(const NesPpu *p, const uint8_t *s, unsigned row)
{
    unsigned h = sprite_height(p), tile = s[1], table;
    if (s[2] & 0x80u) {
        row = h - 1u - row;
    }
    if (p->ctrl & NES_CTRL_TALL) {
        table = (tile & 1u) << 12;
        tile &= 0xFEu;
        if (row >= 8) {
            tile++;
            row -= 8;
        }
    } else {
        table = (unsigned)(p->ctrl & NES_CTRL_SPRITES) << 9;
    }
    return table | tile << 4 | row;
}

/* Secondary OAM's slot `i` fetched into unit i, its pixels onto the next line's: none if out
 * of range at the height 2000h says now (AccuracyCoin), the line's low 8 bits against its Y
 * (the pre-render line's: line 0's sprites from the secondary OAM as it was left). Out of
 * range, the chip still reads a pattern (the row's low bits): only a latch sees it. */
static void fetch_sprite(NesPpu *p, unsigned i)
{
    const uint8_t *s = p->sec + i * 4u;
    NesPpuSprite *u = &p->unit[i];
    unsigned h = sprite_height(p), row = ((p->line & 0xFFu) - s[0]) & 0xFFFFu, table;
    const uint8_t *page;
    u->attr = s[2];
    u->counter = s[3];
    u->lo = u->hi = 0;
    if (row >= h) {
        if (p->latched) {
            nes_ppu_latch_read(p, sprite_address(p, s, row & (h - 1u)) + 8u);
        }
        return;
    }
    table = sprite_address(p, s, row);
    page = nes_ppu_sprite_pages(p)[table >> 10] + (table & 0x3FFu);
    u->lo = page[0];
    u->hi = page[8];
    nes_ppu_latch_read(p, table + 8u);
    if (s[2] & 0x40u) {
        u->lo = nes_ppu_flip(u->lo);
        u->hi = nes_ppu_flip(u->hi);
    }
    put_unit(p, p->spr_cur ^ 1u, i);
}

/* ---- Pixels --------------------------------------------------------------------- */

/* A pixel's color from its background's palette index and its sprite's byte (0: none). */
CORE_FORCE_INLINE uint16_t mix(NesPpu *p, unsigned x, unsigned b, unsigned s)
{
    if ((s & NES_SPR_ZERO) && (b & 3u) != 0 && x != NES_PICTURE_WIDTH - 1u) {
        p->status |= NES_STATUS_HIT;
    }
    return p->colors[s != 0 && ((b & 3u) == 0 || !(s & NES_SPR_BEHIND)) ? s & 0x1Fu : b];
}

/* Eight pixels from x (a multiple of 8, past the left columns) at once: each byte of the
 * words a pixel (the background's below 10h, the sprite's below 80h). */
static void mix8(NesPpu *p, uint16_t *out, unsigned x, const uint8_t *bg, const uint8_t *spr)
{
    static const uint8_t NOT_LAST[8] = { 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00 };
    uint64_t b, s, b_on, s_on, front, m, hit;
    uint8_t px[8];
    unsigned i;
    memcpy(&b, bg, 8);
    memcpy(&s, spr, 8);
    if (s == 0) {
        for (i = 0; i < 8; i++) {
            out[x + i] = p->colors[bg[i]];
        }
        return;
    }
    b_on = ((b & BYTES_03) + BYTES_7F) & BYTES_80;         /* 80h where opaque */
    s_on = (s + BYTES_7F) & BYTES_80;
    front = s_on & ~(b_on & (s << 2));                     /* NES_SPR_BEHIND moved to 80h */
    hit = b_on & (s << 1);                                 /* NES_SPR_ZERO moved to 80h */
    if (x + 8u == NES_PICTURE_WIDTH) {
        uint64_t not_last;
        memcpy(&not_last, NOT_LAST, 8);
        hit &= not_last;
    }
    if (hit & BYTES_80) {
        p->status |= NES_STATUS_HIT;
    }
    m = (front >> 7) * 0xFFu;
    b = (s & BYTES_1F & m) | (b & ~m);
    memcpy(px, &b, 8);
    for (i = 0; i < 8; i++) {
        out[x + i] = p->colors[px[i]];
    }
}

/* The line's pixels [x0, x1). */
static void draw(NesPpu *p, unsigned x0, unsigned x1)
{
    static const uint8_t NONE[8] = { 0 };
    uint16_t *out = p->picture[p->line];
    const uint8_t *bg = p->bg + p->x, *spr = p->spr[p->spr_cur];
    unsigned m = p->mask, x;
    bool tiles = (m & NES_MASK_TILES) != 0;
    unsigned bg_from = !tiles ? 256u : (m & NES_MASK_TILES_LEFT) ? 0u : 8u;
    unsigned spr_from = !(m & NES_MASK_SPRITES) ? 256u : (m & NES_MASK_SPRITES_LEFT) ? 0u : 8u;
    if (!(m & NES_MASK_RENDER)) {
        uint16_t c = nes_ppu_blank_color(p);
        for (x = x0; x < x1; x++) {
            out[x] = c;
        }
        return;
    }
    if (!p->spr_any[p->spr_cur] || spr_from >= 256u) {
        for (x = x0; x < x1 && x < bg_from; x++) {
            out[x] = p->colors[0];
        }
        for (; x < x1; x++) {
            out[x] = p->colors[bg[x]];
        }
        return;
    }
    for (x = x0; x < x1 && (x < 8u || (x & 7u) != 0); x++) {
        out[x] = mix(p, x, x >= bg_from ? bg[x] : 0u, x >= spr_from ? spr[x] : 0u);
    }
    for (; x + 8u <= x1; x += 8u) {
        mix8(p, out, x, tiles ? bg + x : NONE, spr + x);
    }
    for (; x < x1; x++) {
        out[x] = mix(p, x, tiles ? bg[x] : 0u, spr[x]);
    }
}

/* ---- A12, for a mapper that counts its rises ---------------------------------------- */

/* A12 as the fetches drive it, at the dots they put their addresses out (NESdev's frame
 * timing): on a rendering line, dots 1-256 and 321-336 fetch a tile each 8 dots (its name at
 * 8k + 1 and its attribute at 8k + 3, low; its pattern's bytes at 8k + 5 and 8k + 7, A12 the
 * background's table); dots 257-320 a sprite slot each 8 (a name at 257 + 8i and 259 + 8i,
 * low; its pattern's bytes at 261 + 8i and 263 + 8i, A12 its table: PPUCTRL's for 8 x 8, its
 * tile's bit 0 for 8 x 16, tile FFh's for an empty slot); names at 337 and 339. Every fetch
 * is at an odd dot. A rise counts after A12_DOTS low. Highs whose lows between are shorter
 * are one run, taken at once (the tiles' lows are 4 dots, the slots' 3). */
#define NO_DOT    0xFFFFu
#define TILES_END 257u            /* past the line's tiles' fetches */
#define NEXT_END  337u            /* past the next line's two */
#define SLOT_FETCH 261u           /* sprite slot 0's pattern */

typedef struct A12Line {
    bool    tiles;                /* the background's patterns at 1000h */
    uint8_t slots;                /* bit i: sprite slot i's pattern at 1000h */
} A12Line;

#define pre_line nes_ppu_pre_line

/* The first of a run of tiles' pattern fetches (base + 8k and + 2, k < count) at or after
 * `d`, or NO_DOT. */
static unsigned tile_next(unsigned d, unsigned base, unsigned count)
{
    unsigned q, at;
    if (d <= base) {
        return base;
    }
    q = d - base;
    at = base + (q & ~7u) + ((q & 7u) == 0 ? 0u : (q & 7u) <= 2u ? 2u : 8u);
    return at < base + 8u * count ? at : NO_DOT;
}

/* The last of them before `to`, or NO_DOT. */
static unsigned tile_last(unsigned to, unsigned base, unsigned count)
{
    unsigned q;
    if (to <= base) {
        return NO_DOT;
    }
    q = to - 1u - base;
    if ((q >> 3) >= count) {
        return base + 8u * (count - 1u) + 2u;
    }
    return base + (q & ~7u) + ((q & 7u) >= 2u ? 2u : 0u);
}

/* The first fetch with A12 high at or after `d`, or NO_DOT. */
static unsigned next_high(const A12Line *t, unsigned d)
{
    unsigned at, first = d <= SLOT_FETCH ? 0u : (d - SLOT_FETCH + 7u) >> 3, slots;
    if (t->tiles && d < TILES_END && (at = tile_next(d, 5u, 32u)) != NO_DOT) {
        return at;
    }
    slots = first < 8u ? t->slots & (0xFFu << first) : 0u;
    if (slots != 0) {
        return SLOT_FETCH + 8u * lowest_bit(slots);
    }
    return t->tiles ? tile_next(d, 325u, 2u) : NO_DOT;
}

/* The first fetch with A12 low at or after `d`, or NO_DOT. */
static unsigned next_low(const A12Line *t, unsigned d)
{
    unsigned f = d | 1u;
    if (f < TILES_END || (f >= 321u && f < NEXT_END)) {
        if (t->tiles && ((f - 1u) & 4u)) {
            f = (f | 7u) + 2u;                     /* a pattern's: the next name */
        }
    } else if (f < 321u) {
        unsigned slot = (f - 257u) >> 3;
        if (((f - 257u) & 4u) && ((t->slots >> slot) & 1u)) {
            f = 265u + 8u * slot;                  /* a pattern's: the next slot's name */
        }
    }
    return f <= 339u ? f : NO_DOT;
}

/* The highest bit of a slots' byte (not 0). */
static unsigned highest_slot(unsigned slots)
{
    unsigned i = 7;
    while (!((slots >> i) & 1u)) {
        i--;
    }
    return i;
}

/* The last fetch with A12 high before `to`, or NO_DOT. */
static unsigned last_high(const A12Line *t, unsigned to)
{
    unsigned slots = 0;
    if (t->tiles && to > 325u) {
        return tile_last(to, 325u, 2u);
    }
    if (to > SLOT_FETCH) {
        unsigned top = (to - SLOT_FETCH - 1u) >> 3;
        slots = t->slots & ((2u << (top < 7u ? top : 7u)) - 1u);
    }
    if (slots != 0) {
        return SLOT_FETCH + 8u * highest_slot(slots);
    }
    return t->tiles ? tile_last(to, 5u, 32u) : NO_DOT;
}

/* Where the high run A12 is in at `d` ends: its fall, the runs that follow within A12_DOTS
 * joined (NO_DOT: past the line). */
static unsigned run_end(const A12Line *t, unsigned d)
{
    for (;;) {
        unsigned f, h, slot = d > SLOT_FETCH && d <= 321u ? (d - SLOT_FETCH - 1u) >> 3 : 8u;
        if (t->tiles && d >= 2u && d < TILES_END) {
            f = TILES_END;
        } else if (t->tiles && d >= 322u && d < NEXT_END) {
            f = NEXT_END;
        } else if (slot < 8u && ((t->slots >> slot) & 1u)) {
            /* the slots at 1000h in a row: lows of 3 dots between */
            f = 257u + 8u * (slot + 1u + lowest_bit(~((unsigned)t->slots >> (slot + 1u))));
        } else {
            f = next_low(t, d);
        }
        h = f == NO_DOT ? NO_DOT : next_high(t, f);
        if (h == NO_DOT || h - f >= A12_DOTS) {
            return f;
        }
        d = h + 1u;
    }
}

/* A12 at `to` as the fetches left it (a run taken at once may have fallen within), for
 * fetches that change there. */
static void settle(const A12Line *t, NesA12 *s, unsigned to, EmuTime start, uint32_t div)
{
    unsigned h, low;
    if (!s->high) {
        return;
    }
    h = last_high(t, to);
    low = next_low(t, h == NO_DOT ? 0u : h + 1u);
    if (low < to) {
        s->high = false;
        s->fall = start + (EmuTime)low * div;
    }
}

/* The next rise that counts in dots [*dot, to) of a rendering line of fetches `t` whose dot 0
 * starts at `start`: its dot, *dot past it; NO_DOT if none, *dot `to` and `*next` the dot of
 * A12's next change (a run's end, or a rise), NO_DOT if none on the line. */
static unsigned next_rise(const A12Line *t, NesA12 *s, unsigned *dot, unsigned to,
                          EmuTime start, uint32_t div, unsigned *next)
{
    unsigned d = *dot;
    for (;;) {
        if (s->high) {
            unsigned f = run_end(t, d);
            if (f >= to) {
                *next = f;
                break;
            }
            s->high = false;
            s->fall = start + (EmuTime)f * div;
            d = f + 1u;
        } else {
            unsigned h = next_high(t, d);
            if (h >= to) {
                *next = h;
                break;
            }
            s->high = true;
            d = h + 1u;
            if (start + (EmuTime)h * div - s->fall >= (EmuTime)A12_DOTS * div) {
                *dot = d;
                return h;
            }
        }
    }
    *dot = to;
    return NO_DOT;
}

/* Line `line`'s fetches: its sprite slots from the secondary OAM if `evaluated` (the
 * pre-render line's: line 239's evaluation, which it does not redo), else as the evaluation
 * will find them. */
static A12Line line_fetches(NesPpu *p, unsigned line, bool evaluated)
{
    A12Line t;
    unsigned bits = 0, count = 0;
    t.tiles = (p->ctrl & NES_CTRL_TILES) != 0;
    if (!(p->ctrl & NES_CTRL_TALL)) {
        t.slots = (p->ctrl & NES_CTRL_SPRITES) ? 0xFFu : 0u;
        return t;
    }
    if (evaluated) {
        for (count = 0; count < 8u; count++) {
            bits |= (p->sec[count * 4u + 1u] & 1u) << count;
        }
    } else {
        uint64_t found;
        if (!p->in_range_valid) {
            build_in_range(p);
        }
        found = p->in_range[CORE_MIN(line, VISIBLE_LINES - 1u)];
        for (; found != 0 && count < 8u; found &= found - 1u) {
            bits |= (p->oam[lowest_bit(found) * 4u + 1u] & 1u) << count++;
        }
    }
    t.slots = (uint8_t)(bits | 0xFFu << count);   /* an empty slot: tile FFh, at 1000h */
    return t;
}

/* Dots [from, to) of a rendering line: A12's counted rises given (nothing to do before
 * a12_next, the line's next change as its fetches are). */
static void a12_run(NesPpu *p, unsigned from, unsigned to)
{
    A12Line t;
    EmuTime start;
    unsigned dot = from, h, next;
    if (to <= p->a12_next) {
        return;
    }
    t = line_fetches(p, p->line, from > EVALUATE_DOT || p->line == pre_line(p));
    start = p->time - (EmuTime)from * p->div;
    while ((h = next_rise(&t, &p->a12, &dot, to, start, p->div, &next)) != NO_DOT) {
        p->a12_rise(p->a12_user, start + (EmuTime)h * p->div);
    }
    p->a12_next = (uint16_t)next;
}

/* The fetches about to change (PPUCTRL's tables, rendering): A12 as they left it. */
static void a12_settle(NesPpu *p)
{
    if (p->a12_rise != NULL && (p->mask & NES_MASK_RENDER) &&
        (p->line < VISIBLE_LINES || p->line == pre_line(p))) {
        A12Line t = line_fetches(p, p->line, p->dot > EVALUATE_DOT || p->line == pre_line(p));
        settle(&t, &p->a12, p->dot, p->time - (EmuTime)p->dot * p->div, p->div);
    }
    p->a12_next = 0;
    p->a12_dirty = true;
}

void nes_ppu_a12_drive(NesPpu *p, bool high, EmuTime when)
{
    if (high == p->a12.high) {
        return;
    }
    p->a12.high = high;
    if (!high) {
        p->a12.fall = when;
    } else if (when - p->a12.fall >= (EmuTime)A12_DOTS * p->div && when >= p->replayed) {
        p->a12_rise(p->a12_user, when);
    }
}

void nes_ppu_watch_a12(NesPpu *p, NesA12Fn rise, void *user)
{
    p->a12_rise = rise;
    p->a12_user = user;
    p->a12_dirty = false;
}

EmuTime nes_ppu_a12_rise_at(NesPpu *p, unsigned count, EmuTime *horizon)
{
    NesA12 s = p->a12;
    unsigned line = p->line, dot = p->dot, n, h, rises = 0, same = 0, next;
    bool last_visible = false;
    uint64_t line_ticks = (uint64_t)NES_DOTS * p->div;
    EmuTime start = p->time - (EmuTime)dot * p->div;
    bool odd = p->odd, tall = (p->ctrl & NES_CTRL_TALL) != 0;
    /* the secondary OAM holds what the pre-render line fetches (line 239 evaluated) */
    bool held = line >= VISIBLE_LINES || (line == VISIBLE_LINES - 1u && dot > EVALUATE_DOT);
    A12Line t, last = { false, 0 };
    *horizon = EMU_TIME_NEVER;
    if (p->exact && count != 0) {
        *horizon = p->time + p->div + p->div / 2u;   /* by the dot: asked again past the next */
        return EMU_TIME_NEVER;
    }
    if (count == 0 || !(p->mask & NES_MASK_RENDER)) {
        return EMU_TIME_NEVER;
    }
    for (n = 0; n <= p->chip->lines; n++) {
        bool pre = line == pre_line(p);
        unsigned dots = pre && odd && p->chip->odd_skip ? LAST_DOT : NES_DOTS;
        if (line < VISIBLE_LINES || pre) {
            t = line_fetches(p, line, pre ? held : n == 0 && dot > EVALUATE_DOT);
            same = dot == 0 && !pre && last_visible && t.tiles == last.tiles &&
                           t.slots == last.slots
                       ? same + 1u
                       : 0u;
            if (same >= 2u && count > rises) {
                /* as the line before, which was as its own: its rises (8 x 8: the same
                 * lines to the picture's end at once) */
                unsigned lines = 1;
                if (!tall) {
                    lines = rises == 0 ? VISIBLE_LINES - line : (count - 1u) / rises;
                    lines = CORE_MAX(1u, CORE_MIN(lines, VISIBLE_LINES - line));
                }
                count -= lines * rises;
                s.fall += lines * line_ticks;
                start += lines * line_ticks;
                line += lines;
                n += lines - 1u;
                continue;
            }
            rises = 0;
            while ((h = next_rise(&t, &s, &dot, NES_DOTS, start, p->div, &next)) != NO_DOT) {
                rises++;
                if (--count == 0) {
                    return start + (EmuTime)h * p->div;
                }
            }
            last = t;
        }
        last_visible = line < VISIBLE_LINES;
        start += (EmuTime)dots * p->div;
        dot = 0;
        if (++line == p->chip->lines) {
            line = 0;
            odd = !odd;
            held = false;
        }
    }
    *horizon = start;
    return EMU_TIME_NEVER;
}

/* ---- Lines ---------------------------------------------------------------------- */

CORE_FORCE_INLINE bool span_has(unsigned from, unsigned to, unsigned dot)
{
    return from <= dot && dot < to;
}

void nes_ppu_corrupt_oam(NesPpu *p)
{
    unsigned row = p->corrupt_row & 0x1Fu;
    p->corrupt = false;
    memcpy(p->oam + row * 8u, p->oam, 8);
    p->sec[row] = p->sec[0];
    p->in_range_valid = false;
}

/* What renders from dot 257: the sprites' fetches, v's copies, the next line's tiles. */
static void line_end(NesPpu *p, unsigned from, unsigned to, bool pre)
{
    unsigned i;
    if (span_has(from, to, 256u)) {
        inc_y(p);
    }
    if (span_has(from, to, SPRITES_DOT)) {
        p->v = (uint16_t)((p->v & ~V_HORI) | (p->t & V_HORI));
    }
    if (from < SPRITES_DOT + 64u && to > SPRITES_DOT) {
        p->oam_addr = 0;
        for (i = 0; i < 8; i++) {
            if (span_has(from, to, SPRITES_DOT + i * 8u + SPRITE_PATTERN)) {
                fetch_sprite(p, i);
            }
        }
    }
    if (pre && from < VERT_TO && to > VERT_FROM) {
        p->v = (uint16_t)((p->v & ~V_VERT) | (p->t & V_VERT));
    }
    if (from <= NEXT_TILES && to >= NEXT_TILES + 16u && whole(p)) {
        fetch_whole(p, 0, 2);
    } else if (to > NEXT_TILES) {
        fetch_tile(p, NEXT_TILES, 0, from, to);
        fetch_tile(p, NEXT_TILES + 8u, 1, from, to);
    }
    if (span_has(from, to, CLEAR_UNITS)) {
        p->oam2_addr = 0;   /* the secondary OAM's address reset */
        p->oam2_full = false;
    }
}

CORE_FORCE_INLINE void line_flags(NesPpu *p, unsigned from, unsigned to)
{
    if (!span_has(from, to, 1u)) {
        return;
    }
    if (p->line == p->chip->vblank_line) {
        if (!p->suppress) {
            p->status |= NES_STATUS_VBLANK;
            if (p->ctrl & NES_CTRL_NMI) {
                EmuTime at = p->time + (EmuTime)(1u - from) * p->div;
                if (at >= p->replayed) {
                    p->nmi_edge = at;
                }
            }
        }
        p->suppress = false;
    } else if (p->line == pre_line(p)) {
        p->status &= (uint8_t)~(NES_STATUS_VBLANK | NES_STATUS_HIT | NES_STATUS_OVERFLOW);
    }
}

void nes_ppu_line_flags(NesPpu *p, unsigned from, unsigned to)
{
    line_flags(p, from, to);
}

/* Dots [from, to) of the current line. */
static void run_line(NesPpu *p, unsigned from, unsigned to)
{
    unsigned line = p->line, i;
    bool visible = line < VISIBLE_LINES, pre = line == pre_line(p);
    bool rendering = (p->mask & NES_MASK_RENDER) != 0;
    line_flags(p, from, to);
    if (!visible && !pre) {
        nes_ppu_oam_refresh(p, line, from, to);
        return;
    }
    if (rendering) {
        if (p->corrupt_off) {
            p->corrupt_off = false;
            p->corrupt = true;
            p->corrupt_row = p->oam2_addr;
        }
        if (p->corrupt) {
            nes_ppu_corrupt_oam(p);
        }
        if (from < 257u) {
            fetch_tiles(p, from, to);
        }
    }
    if (visible && from < 257u && to > 1u) {
        draw(p, from > 1u ? from - 1u : 0u, (to < 257u ? to : 257u) - 1u);
    }
    if (!rendering) {
        if (span_has(from, to, SPRITES_DOT)) {
            p->zero_cur = p->zero_next;
        }
        if (span_has(from, to, CLEAR_UNITS)) {
            for (i = 0; i < 8; i++) {
                p->unit[i].counter = 0;   /* drawn at once when rendering is on again */
            }
        }
        return;
    }
    if (visible && span_has(from, to, EVALUATE_DOT)) {
        evaluate(p);
    } else if (pre && span_has(from, to, EVALUATE_DOT + 1u)) {
        p->zero_next = false;   /* its evaluation only reads: no sprite 0 */
    }
    if (p->overflow_dot != 0 && span_has(from, to, p->overflow_dot)) {
        p->status |= NES_STATUS_OVERFLOW;
    }
    if (span_has(from, to, SPRITES_DOT)) {
        p->zero_cur = p->zero_next;
    }
    if (to > 256u) {
        line_end(p, from, to, pre);
    }
    if (p->a12_rise != NULL) {
        a12_run(p, from, to);
    }
}

void nes_ppu_next_line(NesPpu *p)
{
    unsigned next;
    p->dot = 0;
    if (p->line == VISIBLE_LINES - 1u) {
        p->pictures++;
        p->picture_at = p->time;
    }
    if (++p->line == p->chip->lines) {
        p->line = 0;
        p->frame++;
        p->odd = !p->odd;
    }
    p->skip = false;
    p->a12_next = 0;
    p->overflow_dot = 0;
    p->spr_cur ^= 1u;
    next = p->spr_cur ^ 1u;
    if (p->spr_any[next]) {
        memset(p->spr[next], 0, sizeof p->spr[next]);
        p->spr_any[next] = false;
    }
    p->start.valid = false;
    p->access_count = 0;
    if (p->line_fn != NULL) {   /* last: what it maps is the new line's */
        p->line_fn(p->line_user, p->line, p->chip->lines, (p->mask & NES_MASK_RENDER) != 0,
                   p->time + NES_PPU_LINE_DOT * p->div);
    }
}

void nes_ppu_sync(NesPpu *p, EmuTime now)
{
    for (;;) {
        unsigned end = NES_DOTS, n;
        uint64_t due;
        if (p->exact) {
            nes_ppu_exact_run(p, now);
            if (p->exact) {
                return;
            }
        }
        if (p->time >= now) {
            return;
        }
        if (p->line == pre_line(p) && p->chip->odd_skip && p->dot < LAST_DOT) {
            if (p->dot < LAST_DOT - 1u) {
                end = LAST_DOT - 1u;
            } else {
                p->skip = p->odd && (p->mask & NES_MASK_RENDER);   /* decided at dot 339 */
                end = LAST_DOT;
            }
        }
        due = (now - p->time + p->div - 1u) / p->div;
        n = due < end - p->dot ? (unsigned)due : end - p->dot;
        if (nes_ppu_render_line(p, p->line)) {
            if (p->dot == 0 && n < end && !p->start.valid) {
                nes_ppu_line_snapshot(p);   /* a replay may start here */
            }
            if (p->line < VISIBLE_LINES && p->oam_addr != 0 && (p->mask & NES_MASK_RENDER) &&
                span_has(p->dot, p->dot + n, EVALUATE_DOT)) {
                nes_ppu_exact_begin(p, p->time);   /* the evaluation from OAMADDR */
                continue;
            }
        }
        run_line(p, p->dot, p->dot + n);
        p->dot = (uint16_t)(p->dot + n);
        p->time += (EmuTime)n * p->div;
        if (p->dot == NES_DOTS || (p->dot == LAST_DOT && p->skip)) {
            nes_ppu_next_line(p);   /* the odd frame's last dot skipped */
        }
    }
}

/* ---- Timing ---------------------------------------------------------------------- */

EmuTime nes_ppu_time_of(const NesPpu *p, unsigned line, unsigned dot)
{
    uint64_t frame = (uint64_t)p->chip->lines * NES_DOTS;
    uint64_t here = (uint64_t)p->line * NES_DOTS + p->dot, there = (uint64_t)line * NES_DOTS + dot;
    uint64_t dots = there >= here ? there - here : frame - here + there;
    bool skip = p->dot == LAST_DOT ? p->skip
                                   : p->chip->odd_skip && p->odd && (p->mask & NES_MASK_RENDER);
    if (there < here && skip) {
        dots--;   /* this frame's pre-render line ends a dot early */
    }
    return p->time + dots * p->div;
}

EmuTime nes_ppu_next_nmi(const NesPpu *p)
{
    if (!(p->ctrl & NES_CTRL_NMI)) {
        return EMU_TIME_NEVER;
    }
    /* Suppressed: past the dot, then the next frame's (looked at again there). */
    return nes_ppu_time_of(p, p->chip->vblank_line, p->suppress ? 2u : 1u);
}

/* ---- Registers ------------------------------------------------------------------- */

/* The latch with the bits not refreshed for too long decayed. */
static uint8_t latch_value(const NesPpu *p)
{
    uint8_t value = p->latch;
    unsigned i;
    for (i = 0; i < 8; i++) {
        if (p->frame - p->latch_frame[i] > DECAY_FRAMES) {
            value &= (uint8_t)~(1u << i);
        }
    }
    return value;
}

/* The latch's bits `bits` refreshed from `value`. */
void nes_ppu_refresh(NesPpu *p, uint8_t value, uint8_t bits)
{
    unsigned i;
    p->latch = (uint8_t)((latch_value(p) & ~bits) | (value & bits));
    for (i = 0; i < 8; i++) {
        if ((bits >> i) & 1u) {
            p->latch_frame[i] = p->frame;
        }
    }
}

/* Whether the chip is rendering: lines it draws or pre-renders, with PPUMASK's bits on. */
static bool rendering(const NesPpu *p)
{
    return (p->mask & NES_MASK_RENDER) && (p->line < VISIBLE_LINES || p->line == pre_line(p));
}

/* The CPU moved v while the chip does not render: A12 on the bus is v's. */
static void a12_bus(NesPpu *p, EmuTime now)
{
    bool high = (p->v & 0x1000u) != 0;
    if (p->a12_rise == NULL || rendering(p) || high == p->a12.high) {
        return;
    }
    p->a12.high = high;
    p->a12_next = 0;
    p->a12_dirty = true;
    if (!high) {
        p->a12.fall = now;
    } else if (now - p->a12.fall >= (EmuTime)A12_DOTS * p->div) {
        p->a12_rise(p->a12_user, now);
    }
}

/* PPUDATA's access done: v moves on (while rendering, its two increments at once). */
static void data_increment(NesPpu *p)
{
    if (rendering(p)) {
        inc_x(p);
        inc_y(p);
    } else {
        p->v = (uint16_t)((p->v + ((p->ctrl & NES_CTRL_INC32) ? 32u : 1u)) & 0x7FFFu);
    }
}

/* OAMDATA as read (the exact path's while rendering: what the evaluation has on its bus). */
static uint8_t oam_value(const NesPpu *p)
{
    if (rendering(p) && p->line < VISIBLE_LINES && p->dot >= 1 && p->dot <= 64) {
        return 0xFF;   /* the secondary OAM's clearing */
    }
    return p->oam[p->oam_addr];
}

uint8_t nes_ppu_peek(const NesPpu *p, unsigned reg)
{
    switch (reg & 7u) {
    case 2:
        return (uint8_t)((p->status & 0xE0u) | (latch_value(p) & 0x1Fu));
    case 4:
        return oam_value(p);
    case 7:   /* the palette's 6 bits, greyscale's 2 */
        return (p->v & 0x3F00u) == 0x3F00u
                   ? (uint8_t)((p->palette[palette_index(p->v)] &
                                ((p->mask & NES_MASK_GREY) ? 0x30u : 0x3Fu)) |
                               (latch_value(p) & 0xC0u))
                   : p->buffer;
    default:
        return latch_value(p);
    }
}

/* ---- The fast path's limits: an access it cannot take, the line's accesses kept ------- */

#define ADDR_SLACK 5u   /* PPUADDR's v as the exact path sets it: 4 dots on, and one */

/* Whether an access of a rendering line needs the exact path: rendering turned on or off;
 * OAMDATA read or PPUDATA accessed while rendering; PPUADDR's v while rendering where tiles
 * are fetched (not in the sprites' fetches of a picture's line). */
static bool needs_exact(const NesPpu *p, bool write, unsigned reg, uint8_t value)
{
    bool on = (p->mask & NES_MASK_RENDER) != 0;
    switch (reg) {
    case 1:
        return write && on != ((value & NES_MASK_RENDER) != 0);
    case 4:
        return !write && on;
    case 6:
        return write && p->w && on &&
               !(p->line < VISIBLE_LINES && p->dot > SPRITES_DOT &&
                 p->dot + ADDR_SLACK <= NEXT_TILES);
    case 7:
        return on;
    default:
        return false;
    }
}

/* An access of a rendering line the fast path takes, kept for the line's replay should the
 * exact path take it on (no room: it does now). */
static void keep(NesPpu *p, uint8_t kind, unsigned reg, uint8_t value, const uint8_t *read,
                 uint8_t *write, EmuTime when)
{
    NesPpuAccess *a;
    if (p->exact || !nes_ppu_render_line(p, p->line)) {
        return;
    }
    if (!p->start.valid) {
        if (p->dot != 0) {
            return;   /* not a line the fast path ran from its start */
        }
        nes_ppu_line_snapshot(p);
    }
    if (p->access_count == NES_PPU_ACCESSES) {
        nes_ppu_exact_begin(p, when);
        return;
    }
    a = &p->accesses[p->access_count++];
    a->time = when;
    a->kind = kind;
    a->reg = (uint8_t)reg;
    a->value = value;
    a->read = read;
    a->write = write;
}

/* An access of a rendering line: the exact path from now if the fast one cannot take it,
 * else kept (reads that change nothing are not). */
static void follow_access(NesPpu *p, bool write, unsigned reg, uint8_t value, EmuTime now)
{
    if (p->exact || !nes_ppu_render_line(p, p->line)) {
        return;
    }
    if (needs_exact(p, write, reg, value)) {
        nes_ppu_exact_begin(p, now);
    } else if (write || reg == 2 || reg == 7) {
        keep(p, write ? ACCESS_WRITE : ACCESS_READ, reg, value, NULL, NULL, now);
    }
}

/* ---- Registers (the fast path's, those of both) --------------------------------------- */

void nes_ppu_write_ctrl(NesPpu *p, uint8_t value, EmuTime now)
{
    if ((value & NES_CTRL_NMI) && !(p->ctrl & NES_CTRL_NMI) &&
        (p->status & NES_STATUS_VBLANK) && now >= p->replayed) {
        p->nmi_edge = now;
    }
    if ((value ^ p->ctrl) & NES_CTRL_TALL) {
        p->in_range_valid = false;
    }
    if ((value ^ p->ctrl) & (NES_CTRL_SPRITES | NES_CTRL_TILES | NES_CTRL_TALL)) {
        if (p->exact) {
            p->a12_dirty = true;
        } else {
            a12_settle(p);   /* the fetches' tables */
        }
    }
    p->ctrl = value;
    p->t = (uint16_t)((p->t & ~(V_NT_X | V_NT_Y)) | (value & NES_CTRL_NAMETABLE) << 10);
}

/* OAMDATA written: while rendering not written, the address moves on a sprite. */
void nes_ppu_write_oam(NesPpu *p, uint8_t value)
{
    if (rendering(p)) {
        p->oam_addr = (uint8_t)((p->oam_addr + 4u) & 0xFCu);
        return;
    }
    nes_ppu_poke_oam(p, p->oam_addr++, value);
    if (p->ctrl & NES_CTRL_TALL) {
        p->a12_dirty = true;   /* the tiles' tables */
    }
}

void nes_ppu_write_scroll(NesPpu *p, uint8_t value)
{
    if (!p->w) {
        p->t = (uint16_t)((p->t & ~V_COARSE_X) | value >> 3);
        p->x = value & 7u;
    } else {
        p->t = (uint16_t)((p->t & ~(V_FINE_Y | V_COARSE_Y)) | (value & 7u) << 12 |
                          (value & 0xF8u) << 2);
    }
    p->w = !p->w;
}

uint8_t nes_ppu_read(NesPpu *p, unsigned reg, EmuTime now)
{
    uint8_t value;
    nes_ppu_sync(p, now);
    reg &= 7u;
    follow_access(p, false, reg, 0, now);
    value = nes_ppu_peek(p, reg);
    switch (reg) {
    case 2:
        if (p->line == p->chip->vblank_line && p->dot == 1u) {
            p->suppress = true;                  /* its dot next: neither the flag nor NMI */
        }
        if (value & (NES_STATUS_HIT | NES_STATUS_OVERFLOW)) {   /* cleared by then? */
            EmuTime clear = nes_ppu_time_of(p, pre_line(p), 1u);
            if (clear <= now + (p->div * FLAGS_LATE + 7u) / 8u) {
                value &= (uint8_t)~(NES_STATUS_HIT | NES_STATUS_OVERFLOW);
            }
        }
        p->status &= (uint8_t)~NES_STATUS_VBLANK;
        p->w = false;
        nes_ppu_refresh(p, value, 0xE0u);
        break;
    case 4:
        if (p->exact) {
            value = nes_ppu_exact_read(p, reg, value, now);
        }
        nes_ppu_refresh(p, value, 0xFFu);
        break;
    case 7:
        if (p->exact) {
            value = nes_ppu_exact_read(p, reg, value, now);
            break;
        }
        if (p->data_read != EMU_TIME_NEVER && now - p->data_read < DATA_BUSY * p->div) {
            value = latch_value(p);   /* in the last read's wake: ignored, the bus's byte */
            break;
        }
        p->data_read = now;
        if ((p->v & 0x3F00u) == 0x3F00u) {
            p->buffer = memory_read(p, (uint16_t)(p->v & 0x2FFFu));   /* the nametable below */
            nes_ppu_refresh(p, value, 0x3Fu);
        } else {
            p->buffer = memory_read(p, p->v);
            nes_ppu_latch_read(p, p->v & 0x3FFFu);
            nes_ppu_refresh(p, value, 0xFFu);
        }
        data_increment(p);
        a12_bus(p, now);
        break;
    default:
        break;
    }
    return value;
}

void nes_ppu_write(NesPpu *p, unsigned reg, uint8_t value, EmuTime now)
{
    nes_ppu_sync(p, now);
    reg &= 7u;
    nes_ppu_refresh(p, value, 0xFFu);
    follow_access(p, true, reg, value, now);
    if (p->exact) {
        nes_ppu_exact_write(p, reg, value, now);
        return;
    }
    switch (reg) {
    case 0:
        nes_ppu_write_ctrl(p, value, now);
        break;
    case 1:
        if (((value & NES_MASK_RENDER) != 0) != ((p->mask & NES_MASK_RENDER) != 0)) {
            a12_settle(p);   /* fetching or not */
        }
        p->mask = value;
        nes_ppu_update_colors(p);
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
            p->v = p->t;
            a12_bus(p, now);
        }
        p->w = !p->w;
        break;
    case 7:
        memory_write(p, p->v, value);
        data_increment(p);
        a12_bus(p, now);
        break;
    default:
        break;
    }
}

/* ---- Life ------------------------------------------------------------------------- */

void nes_ppu_init(NesPpu *p, const NesPpuChip *chip, uint32_t ticks_per_dot)
{
    unsigned i;
    memset(p, 0, sizeof *p);
    p->chip = chip;
    p->div = ticks_per_dot;
    for (i = 0; i < 256; i++) {
        p->spread[i] = spread((uint8_t)i);
    }
    for (i = 0; i < 8; i++) {
        p->chr[i] = NO_CHR;
    }
    for (i = 0; i < 4; i++) {
        p->nt_write[i] = p->vram + (i & 1u) * 0x400u;   /* vertical mirroring until mapped */
        p->nt[i] = p->nt_write[i];
    }
    nes_color_table(chip, p->rgb);
    p->nmi_edge = EMU_TIME_NEVER;
}

void nes_ppu_reset(NesPpu *p, EmuTime now)
{
    nes_ppu_sync(p, now);
    p->ctrl = 0;
    p->mask = 0;
    p->a12_next = 0;
    p->w = false;
    p->x = 0;
    p->t = 0;
    p->buffer = 0;
    p->data_read = EMU_TIME_NEVER;
    p->nmi_edge = EMU_TIME_NEVER;
    nes_ppu_update_colors(p);
}

void nes_ppu_power_on(NesPpu *p, EmuTime now)
{
    p->time = now;
    p->line = 0;
    p->dot = 0;
    p->odd = false;
    p->status = 0;
    p->oam_addr = 0;
    p->v = 0;
    p->latch = 0;
    p->suppress = false;
    p->a12.high = false;
    p->a12.fall = 0;
    memset(p->latch_frame, 0, sizeof p->latch_frame);
    memset(p->oam, 0, sizeof p->oam);
    p->in_range_valid = false;
    memset(p->vram, 0, sizeof p->vram);
    memset(p->spr, 0, sizeof p->spr);
    p->spr_any[0] = p->spr_any[1] = false;
    memset(p->sec, 0xFF, sizeof p->sec);
    memset(p->unit, 0, sizeof p->unit);
    p->oam2_addr = 0;
    p->oam2_full = false;
    p->zero_next = p->zero_cur = false;
    p->corrupt = p->corrupt_off = false;
    p->exact = false;
    memset(&p->ex, 0, sizeof p->ex);
    p->chr_latch[0] = p->chr_latch[1] = 1u;
    p->start.valid = false;
    p->access_count = 0;
    p->replayed = 0;
    memcpy(p->palette, POWER_PALETTE, sizeof p->palette);
    nes_ppu_reset(p, now);
}

void nes_ppu_map_chr(NesPpu *p, unsigned page, const uint8_t *read, uint8_t *write)
{
    page &= 7u;
    read = read != NULL ? read : NO_CHR;
    if (read != p->chr[page] || write != p->chr_write[page]) {
        keep(p, ACCESS_CHR, page, 0, read, write, p->time);
        p->chr[page] = read;
        p->chr_write[page] = write;
    }
}

void nes_ppu_latch_show(NesPpu *p, unsigned half)
{
    const uint8_t *base = p->latch_page[half][p->chr_latch[half]];
    unsigned i;
    for (i = 0; i < 4u; i++) {
        p->chr[half * 4u + i] = base + i * 0x400u;
        p->chr_write[half * 4u + i] = NULL;
    }
}

void nes_ppu_latch_chr(NesPpu *p, const uint8_t *pages[2][2], unsigned any_row)
{
    unsigned half, which;
    bool on = pages != NULL && pages[0][0] != NULL;
    if (on && !p->latched) {
        p->chr_latch[0] = p->chr_latch[1] = 1u;
    }
    for (half = 0; half < 2u; half++) {
        for (which = 0; which < 2u; which++) {
            const uint8_t *page = on ? pages[half][which] : NULL;
            if (page != p->latch_page[half][which] || on != p->latched ||
                any_row != p->latch_rows) {
                keep(p, ACCESS_LATCH, half * 2u + which, (uint8_t)(any_row | (on ? 4u : 0u)),
                     page, NULL, p->time);
                p->latch_page[half][which] = page;
            }
        }
    }
    p->latched = on;
    p->latch_rows = (uint8_t)any_row;
    for (half = 0; half < 2u && on; half++) {
        for (which = 0; which < 4u; which++) {
            nes_ppu_map_chr(p, half * 4u + which,
                            p->latch_page[half][p->chr_latch[half]] + which * 0x400u, NULL);
        }
    }
}

void nes_ppu_map_sprite_chr(NesPpu *p, const uint8_t *const *pages)
{
    unsigned i;
    bool split = pages != NULL;
    for (i = 0; i < 8u; i++) {
        const uint8_t *page = split ? pages[i] : NULL;
        if (page != p->spr_chr[i] || split != p->spr_split) {
            keep(p, ACCESS_SPR_CHR, i, split, page, NULL, p->time);
            p->spr_chr[i] = page;
        }
    }
    p->spr_split = split;
}

void nes_ppu_ex_attributes(NesPpu *p, const uint8_t *ram, const uint8_t *chr, uint32_t mask)
{
    chr = ram != NULL ? chr : NULL;
    if (ram != p->ex_ram) {
        keep(p, ACCESS_EX, 0, 0, ram, NULL, p->time);
    }
    if (chr != p->ex_chr) {
        keep(p, ACCESS_EX, 1, 0, chr, NULL, p->time);
    }
    p->ex_ram = ram;
    p->ex_chr = chr;
    p->ex_mask = mask;
}

void nes_ppu_watch_lines(NesPpu *p, NesLineFn fn, void *user)
{
    p->line_fn = fn;
    p->line_user = user;
}

void nes_ppu_map_nt(NesPpu *p, unsigned quarter, const uint8_t *read, uint8_t *write)
{
    quarter &= 3u;
    if (read != p->nt[quarter] || write != p->nt_write[quarter]) {
        keep(p, ACCESS_NT, quarter, 0, read, write, p->time);
        p->nt[quarter] = read;
        p->nt_write[quarter] = write;
    }
}

void nes_ppu_picture_rgb(const NesPpu *p, uint32_t *pixels, int stride)
{
    unsigned x, y;
    for (y = 0; y < NES_PICTURE_HEIGHT; y++) {
        uint32_t *row = pixels + (size_t)y * (size_t)stride;
        for (x = 0; x < NES_PICTURE_WIDTH; x++) {
            row[x] = p->rgb[p->picture[y][x] & (NES_COLORS - 1u)];
        }
    }
}
