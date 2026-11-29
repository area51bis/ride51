/*
 * emu/zx/zx_ula.c - The ULA (see zx_ula.h).
 */
#include "emu/zx/zx_ula.h"

#include "core/alloc.h"

#include <string.h>

#define BLOCKS_PER_LINE (ZX_PICTURE_WIDTH / 8)               /* 44 */
#define BLOCKS          (BLOCKS_PER_LINE * ZX_PICTURE_HEIGHT)
#define SCREEN_COLUMNS  32
#define SCREEN_LINES    192

const uint32_t zx_ula_palette[16] = {
    0x000000, 0x0000D7, 0xD70000, 0xD700D7, 0x00D700, 0x00D7D7, 0xD7D700, 0xD7D7D7,
    0x000000, 0x0000FF, 0xFF0000, 0xFF00FF, 0x00FF00, 0x00FFFF, 0xFFFF00, 0xFFFFFF
};

/* Offset of a screen line's first byte in the bitmap (the third, character
 * row and pixel row are interleaved). */
CORE_INLINE unsigned bitmap_line(unsigned y)
{
    return ((y & 0xC0u) << 5) | ((y & 0x07u) << 8) | ((y & 0x38u) << 2);
}

/* The first block of the picture starting at `rel` T-states after its first block or later
 * (BLOCKS if none): blocks are 4 T-states apart in a line, lines line_tstates apart. */
static uint32_t first_block_after(const ZxUla *ula, int64_t start)
{
    uint32_t rel, line, column;
    if (start <= 0) {
        return 0;
    }
    rel = start > (int64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)start;
    line = rel / ula->model->line_tstates;
    column = (rel % ula->model->line_tstates + 3u) / 4u;
    if (column >= BLOCKS_PER_LINE) {
        line++;
        column = 0;
    }
    return line >= ZX_PICTURE_HEIGHT ? BLOCKS : line * BLOCKS_PER_LINE + column;
}

/* The same from frame T-state `t`, of this frame's picture. */
static uint32_t first_block_from(const ZxUla *ula, uint32_t t)
{
    return first_block_after(ula, (int64_t)t - ula->top_tstate);
}

/* The T-states that depend on the timings (early or late), and the
 * contention table from them. */
static void set_timings(ZxUla *ula)
{
    const ZxModel *m = ula->model;
    uint32_t late = ula->late && m->late == ZX_LATE_ULA ? 1u : 0u;
    unsigned line, x;
    ula->screen_tstate = m->screen_tstate + late;
    ula->contention_tstate = m->contention_tstate + late;
    ula->floating_tstate = m->floating_tstate + late;
    ula->top_tstate = (int32_t)ula->screen_tstate - (int32_t)(ZX_BORDER_TOP * m->line_tstates) -
                      ZX_BORDER_LEFT / 2;
    ula->blank_block = first_block_from(ula, m->frame_tstates);
    memset(ula->contention, 0, m->frame_tstates + ZX_CONTENTION_SLACK);
    for (line = 0; line < SCREEN_LINES; line++) {
        for (x = 0; x < m->contended_tstates; x++) {
            ula->contention[ula->contention_tstate + line * m->line_tstates + x] =
                m->contention[x & 7u];
        }
    }
}

void zx_ula_init(ZxUla *ula, const ZxModel *model, const uint8_t *screen)
{
    memset(ula, 0, sizeof *ula);
    ula->model = model;
    ula->screen = screen;
    ula->contention = (uint8_t *)core_alloc(model->frame_tstates + ZX_CONTENTION_SLACK);
    set_timings(ula);
    zx_ula_reset(ula);
}

void zx_ula_set_late(ZxUla *ula, bool late)
{
    ula->late = late;
    set_timings(ula);
    ula->changes++;
}

void zx_ula_set_screen(ZxUla *ula, uint32_t t, const uint8_t *screen)
{
    if (screen != ula->screen) {
        zx_ula_draw_to(ula, t > 3u ? t - 3u : 0u);
        ula->screen = screen;
        ula->changes++;
    }
}

void zx_ula_fini(ZxUla *ula)
{
    core_free(ula->contention);
    ula->contention = NULL;
}

void zx_ula_reset(ZxUla *ula)
{
    ula->border = 7;
    ula->out = 0x07;
    memset(ula->keys, 0, sizeof ula->keys);
    ula->changes++;
}

/* The offsets of the bitmap and attribute bytes of screen line `y`,
 * column `x`. */
CORE_INLINE unsigned bitmap_offset(unsigned y, unsigned x)
{
    return bitmap_line(y) + x;
}

CORE_INLINE unsigned attr_offset(unsigned y, unsigned x)
{
    return 0x1800u + (y >> 3) * SCREEN_COLUMNS + x;
}

/* Eight pixels of the screen from a bitmap byte and an attribute. */
static void draw_cell(const ZxUla *ula, uint8_t *out, unsigned bits, unsigned attr)
{
    unsigned bright = (attr & 0x40u) >> 3, ink = (attr & 7u) | bright;
    unsigned paper = ((attr >> 3) & 7u) | bright, i;
    if ((attr & 0x80u) && ((ula->frames >> 4) & 1u)) {
        bits = ~bits;
    }
    for (i = 0; i < 8; i++) {
        out[i] = (uint8_t)((bits & (0x80u >> i)) ? ink : paper);
    }
}

static void draw_block(ZxUla *ula, uint32_t block)
{
    unsigned row = block / BLOCKS_PER_LINE, column = block % BLOCKS_PER_LINE;
    unsigned y = row - ZX_BORDER_TOP, x = column - ZX_BORDER_LEFT / 8;
    uint8_t *out = &ula->pixels[row][column * 8];
    if (block >= ula->blank_block) {
        memset(out, 0, 8);                       /* past the frame: the retrace */
    } else if (y < SCREEN_LINES && x < SCREEN_COLUMNS) {
        draw_cell(ula, out, ula->screen[bitmap_offset(y, x)], ula->screen[attr_offset(y, x)]);
    } else {
        memset(out, ula->border, 8);
    }
}

static void draw_blocks_to(ZxUla *ula, uint32_t target)
{
    while (ula->next_block < target) {
        draw_block(ula, ula->next_block);
        ula->next_block++;
    }
}

/* Up to frame T-state `t`: this frame's picture, and from where the next one starts (top
 * border before /INT) that one's. */
void zx_ula_draw_to(ZxUla *ula, uint32_t t)
{
    int64_t next = (int64_t)ula->top_tstate + ula->model->frame_tstates;
    if (ula->top_tstate < 0 && (int64_t)t >= next && !ula->next_begun) {
        draw_blocks_to(ula, BLOCKS);                 /* this one's rest */
        ula->next_block = 0;
        ula->next_begun = true;
    }
    draw_blocks_to(ula, ula->next_begun ? first_block_after(ula, (int64_t)t - next)
                                        : first_block_from(ula, t));
}

void zx_ula_refresh(ZxUla *ula, uint32_t t3, uint8_t r, const uint8_t *snow)
{
    const ZxModel *m = ula->model;
    uint32_t rel, line, x, block;
    unsigned group;
    if (t3 + 2u < ula->floating_tstate) {
        return;
    }
    rel = t3 + 2u - ula->floating_tstate;       /* t3 two T-states before a fetch: snow */
    line = rel / m->line_tstates;
    x = rel % m->line_tstates;
    if (line >= SCREEN_LINES || x >= SCREEN_COLUMNS * 4 || (x & 1u)) {
        return;
    }
    group = x >> 3;                               /* the 8 T-state fetch cycle */
    zx_ula_draw_to(ula, t3);
    block = (ZX_BORDER_TOP + line) * BLOCKS_PER_LINE + ZX_BORDER_LEFT / 8 + group * 2u;
    if ((x & 7u) == 0) {
        /* snow: the first pair is read with R as the address's low 7 bits */
        unsigned bitmap = (bitmap_offset(line, group * 2u) & 0x3F80u) | (r & 0x7Fu);
        unsigned attr = (attr_offset(line, group * 2u) & 0x3F80u) | (r & 0x7Fu);
        if (ula->next_block == block) {
            draw_cell(ula, &ula->pixels[block / BLOCKS_PER_LINE][(block % BLOCKS_PER_LINE) * 8],
                      snow[bitmap], snow[attr]);
            ula->next_block++;
            ula->changes++;
        }
    } else if ((x & 7u) == 2u && ula->next_block == block + 1u) {
        /* double: the second pair is not read; the first one is shown again */
        unsigned first = group * 2u;
        block++;
        draw_cell(ula, &ula->pixels[block / BLOCKS_PER_LINE][(block % BLOCKS_PER_LINE) * 8],
                  ula->screen[bitmap_offset(line, first)], ula->screen[attr_offset(line, first)]);
        ula->next_block++;
        ula->changes++;
    }
}

void zx_ula_end_frame(ZxUla *ula)
{
    if (ula->top_tstate < 0) {
        zx_ula_draw_to(ula, ula->model->frame_tstates);   /* the next one's top border */
        ula->next_begun = false;
    } else {
        zx_ula_draw_to(ula, UINT32_MAX);
        ula->next_block = 0;
    }
    ula->frames++;
    if ((ula->frames & 15u) == 0) {
        ula->changes++;                       /* FLASH swaps */
    }
}

void zx_ula_write(ZxUla *ula, uint32_t t, uint8_t value)
{
    if ((value & 7u) != ula->border) {
        zx_ula_draw_to(ula, t > 3u ? t - 3u : 0u);   /* the block holding t takes it */
        ula->border = value & 7u;
        ula->changes++;
    }
    ula->out = value;
}

uint8_t zx_ula_read(const ZxUla *ula, uint8_t high)
{
    unsigned pressed = 0, row;
    bool ear;
    for (row = 0; row < 8; row++) {
        if (!(high & (1u << row))) {
            pressed |= ula->keys[row];
        }
    }
    ear = ula->ear_in_connected ? ula->ear_in
          : (ula->issue2 && !(ula->model->devices & ZX_DEVICE_ISSUE3)) || (ula->out & 0x10u) != 0;
    return (uint8_t)(0xA0u | (ear ? 0x40u : 0u) | (~pressed & 0x1Fu));
}

uint8_t zx_ula_floating(const ZxUla *ula, uint32_t t)
{
    const ZxModel *m = ula->model;
    uint32_t rel, line, x, column;
    if (t < ula->floating_tstate) {
        return 0xFF;
    }
    rel = t - ula->floating_tstate;
    line = rel / m->line_tstates;
    x = rel % m->line_tstates;
    if (line >= SCREEN_LINES || x >= SCREEN_COLUMNS * 4) {
        return 0xFF;
    }
    column = (x >> 3) * 2 + ((x >> 1) & 1u);
    switch (x & 7u) {
    case 0: case 2: return ula->screen[bitmap_line(line) + column];
    case 1: case 3: return ula->screen[0x1800u + (line >> 3) * SCREEN_COLUMNS + column];
    default: return 0xFF;
    }
}

#define LAST_FETCH (SCREEN_COLUMNS * 4u - 5u)   /* the last group's second attribute */

uint8_t zx_ula_last_fetch(const ZxUla *ula, uint32_t t, int64_t *when)
{
    const ZxModel *m = ula->model;
    uint32_t line = SCREEN_LINES - 1u, slot = LAST_FETCH, column;
    int64_t frame = 0;
    if (t < ula->floating_tstate) {
        frame = -(int64_t)m->frame_tstates;          /* the previous frame's last */
    } else {
        uint32_t rel = t - ula->floating_tstate;
        if (rel / m->line_tstates < SCREEN_LINES) {
            line = rel / m->line_tstates;
            slot = rel % m->line_tstates;
            slot = slot > LAST_FETCH ? LAST_FETCH : (slot & 7u) > 3u ? (slot | 3u) & ~4u : slot;
        }
    }
    *when = frame + ula->floating_tstate + (int64_t)line * m->line_tstates + slot;
    column = (slot >> 3) * 2u + ((slot >> 1) & 1u);
    return (slot & 1u) ? ula->screen[attr_offset(line, column)]
                       : ula->screen[bitmap_offset(line, column)];
}

void zx_ula_render(const ZxUla *ula, uint32_t *pixels, int stride)
{
    int y, x;
    for (y = 0; y < ZX_PICTURE_HEIGHT; y++) {
        const uint8_t *in = ula->pixels[y];
        uint32_t *out = pixels + (size_t)y * (size_t)stride;
        for (x = 0; x < ZX_PICTURE_WIDTH; x++) {
            out[x] = zx_ula_palette[in[x]];
        }
    }
}
