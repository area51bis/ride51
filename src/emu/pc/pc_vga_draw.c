/*
 * emu/pc/pc_vga_draw.c - What the VGA shows: text, 16-color planar and
 * 256-color pictures, from the registers and the planes.
 */
#include "emu/pc/pc_vga.h"

#include "core/alloc.h"

#include <limits.h>
#include <string.h>

typedef enum Kind {
    KIND_NONE, KIND_TEXT, KIND_PLANAR, KIND_256, KIND_CGA,
    KIND_LINEAR8, KIND_LINEAR15, KIND_LINEAR16, KIND_LINEAR32   /* the S3's enhanced modes */
} Kind;

/* The S3's pixel formats (CR67h bits 4-7) and the kinds they draw. */
static Kind linear_kind(const PcVga *v)
{
    switch (v->crtc[0x67] >> 4) {
    case 0x3: return KIND_LINEAR15;
    case 0x5: return KIND_LINEAR16;
    case 0xD: return KIND_LINEAR32;
    default:  return (v->crtc[0x3A] & 0x10) ? KIND_LINEAR8 : KIND_NONE;
    }
}

static Kind kind(const PcVga *v)
{
    Kind linear;
    if (v->seq[1] & 0x20) {
        return KIND_NONE;             /* screen off */
    }
    if (!(v->gc[6] & 0x01)) {
        return KIND_TEXT;
    }
    linear = pc_s3_enhanced(v) ? linear_kind(v) : KIND_NONE;
    if (linear != KIND_NONE) {
        return linear;
    }
    if (v->attr[0x10] & 0x40) {
        return KIND_256;
    }
    return (v->gc[5] & 0x20) ? KIND_CGA : KIND_PLANAR;   /* CGA's interleaved 2-bit shift */
}

/* Where the beam is: the frame since the start and its scan line (from 0,
 * the first displayed line, to the vertical total). */
static void beam(const PcVga *v, uint64_t *frame, unsigned *line)
{
    uint64_t dots_per_line = pc_vga_line_dots(v);
    uint64_t per_frame = dots_per_line * pc_vga_total_lines(v);
    uint64_t dots = pc_vga_dots(v);
    *frame = dots / per_frame;
    *line = (unsigned)(dots % per_frame / dots_per_line);
}

uint64_t pc_vga_frames(const PcVga *v)
{
    uint64_t frame;
    unsigned line;
    beam(v, &frame, &line);
    return frame;
}

/* ---- Addressing ---------------------------------------------------------- */

/* How a CRTC address becomes an offset in the planes. */
static unsigned address_shift(const PcVga *v)
{
    if (v->crtc[0x14] & 0x40) {
        return 2;                     /* doubleword mode (13h) */
    }
    return (v->crtc[0x17] & 0x40) ? 0 : 1;   /* byte mode, else word mode (text) */
}

static unsigned start_address(const PcVga *v)
{
    unsigned high = 0;
    if (v->model == PC_VGA_MODEL_S3) {   /* bits 16-20 */
        high = v->crtc[0x69] & 0x1Fu;
        if (high == 0) {
            high = ((v->crtc[0x31] >> 4) & 3u) | (v->crtc[0x51] & 3u) << 2;
        }
    }
    return high << 16 | (unsigned)v->crtc[0x0C] << 8 | v->crtc[0x0D];
}

/* The offset register (with the S3's bits 8-9) counts in words. */
static unsigned row_pitch(const PcVga *v)
{
    unsigned high = 0;
    if (v->model == PC_VGA_MODEL_S3) {
        high = (v->crtc[0x51] & 0x30) ? (v->crtc[0x51] >> 4) & 3u : (v->crtc[0x43] >> 2) & 1u;
    }
    return (v->crtc[0x13] | high << 8) * 2u;
}

static unsigned line_compare(const PcVga *v)
{
    return v->crtc[0x18] | ((v->crtc[7] >> 4) & 1u) << 8 | ((v->crtc[9] >> 6) & 1u) << 9;
}

/* The scan lines of a character row that differ: the CGA's interleave
 * (CRTC 17h bit 0 clear: scan line bit 0 is memory address bit 13) and
 * Hercules' (bit 1 clear: scan line bit 1 is bit 14) make 2 or 4 of them
 * read other memory; otherwise a row's lines all show the same. */
static unsigned distinct_scans(const PcVga *v)
{
    unsigned scans = (v->crtc[9] & 0x1Fu) + 1u, distinct = 1;
    if (!(v->crtc[0x17] & 0x01)) {
        distinct *= 2;
    }
    if (!(v->crtc[0x17] & 0x02)) {
        distinct *= 2;
    }
    return distinct < scans ? distinct : scans;
}

/* Scan lines per picture line in graphics modes: the character row's
 * lines that repeat the same memory, and double scanning. */
static unsigned line_repeat(const PcVga *v)
{
    return ((v->crtc[9] & 0x1Fu) + 1u) / distinct_scans(v) * ((v->crtc[9] & 0x80) ? 2u : 1u);
}

/* ---- Text ------------------------------------------------------------------ */

bool pc_vga_text(const PcVga *v, PcVideoText *out)
{
    unsigned height = (v->crtc[9] & 0x1F) + 1u;
    unsigned start = start_address(v) + ((v->crtc[8] >> 5) & 3u);   /* byte panning */
    unsigned cursor = (unsigned)v->crtc[0x0E] << 8 | v->crtc[0x0F];
    if (v->gc[6] & 0x01) {
        return false;
    }
    out->columns = pc_vga_display_chars(v);
    out->rows = pc_vga_display_lines(v) / (height * ((v->crtc[9] & 0x80) ? 2u : 1u));
    out->char_height = height;
    out->start = start;
    out->pitch = row_pitch(v);
    out->cursor_start = v->crtc[0x0A] & 0x1F;
    out->cursor_end = v->crtc[0x0B] & 0x1F;
    out->cursor = UINT_MAX;
    if (!(v->crtc[0x0A] & 0x20) && cursor >= start && out->pitch > 0) {
        unsigned rel = cursor - start;
        if (rel % out->pitch < out->columns) {
            out->cursor = rel / out->pitch * out->columns + rel % out->pitch;
        }
    }
    out->mono = !(v->misc & 0x01);
    return true;
}

void pc_vga_text_cell(const PcVga *v, const PcVideoText *t, unsigned index, uint8_t *ch,
                      uint8_t *attr)
{
    unsigned row = t->columns > 0 ? index / t->columns : 0;
    unsigned col = t->columns > 0 ? index % t->columns : 0;
    uint32_t at = (t->start + row * t->pitch + col) << address_shift(v);
    *ch = pc_vga_plane(v, 0, at);
    *attr = pc_vga_plane(v, 1, at);
}

/* What a run of lines is drawn with, worked out once for the run. */
typedef struct Span {
    Kind      kind;
    uint32_t  palette[256];   /* the 16 attribute colors, or the 256 of the DAC */
    PcVideoText text;
    unsigned  cursor_at;      /* text: the cursor's CRTC address, or UINT_MAX (off) */
    unsigned  shift;          /* address_shift */
    unsigned  map_a, map_b;   /* character maps */
    bool      chars_on, cursor_on;   /* blinking */
} Span;

static uint32_t dac_color(const PcVga *v, unsigned index)
{
    const uint8_t *rgb = &v->dac[(index & v->pel_mask) * 3];
    return (uint32_t)(rgb[0] * 255 / 63) << 16 | (uint32_t)(rgb[1] * 255 / 63) << 8 |
           (uint32_t)(rgb[2] * 255 / 63);
}

/* The EGA's color of a palette value: rgbRGB on a 350-line display (the
 * misc register's negative vertical sync tells it), else IRGB with dark
 * yellow as brown. */
static uint32_t ega_color(const PcVga *v, unsigned value)
{
    unsigned r, g, b;
    if (v->misc & 0x80) {
        r = ((value >> 2) & 1) * 0xAA + ((value >> 5) & 1) * 0x55;
        g = ((value >> 1) & 1) * 0xAA + ((value >> 4) & 1) * 0x55;
        b = (value & 1) * 0xAA + ((value >> 3) & 1) * 0x55;
    } else {
        unsigned intensity = (value & 0x10) ? 0x55 : 0;
        r = ((value >> 2) & 1) * 0xAA + intensity;
        g = ((value >> 1) & 1) * 0xAA + intensity;
        b = (value & 1) * 0xAA + intensity;
        if ((value & 0x17) == 0x06) {
            g = 0x55;
        }
    }
    return (uint32_t)r << 16 | (uint32_t)g << 8 | b;
}

/* The 16 colors of attributes and planar pixels: the attribute
 * controller's palette, then the DAC (on the EGA, the palette's value). */
static void palette16(const PcVga *v, uint32_t out[16])
{
    unsigned i;
    if (v->model == PC_VGA_MODEL_EGA) {
        for (i = 0; i < 16; i++) {
            out[i] = ega_color(v, v->attr[i] & 0x3F);
        }
        return;
    }
    for (i = 0; i < 16; i++) {
        unsigned index = v->attr[i] & 0x3F;
        if (v->attr[0x10] & 0x80) {
            index = (index & 0x0F) | (v->attr[0x14] & 0x03u) << 4;   /* P5-P4 from color select */
        }
        out[i] = dac_color(v, index | (v->attr[0x14] & 0x0Cu) << 4);
    }
}

static void span_init(const PcVga *v, Span *s)
{
    unsigned i;
    uint64_t f = pc_vga_frames(v);
    s->kind = kind(v);
    s->shift = address_shift(v);
    if (s->kind == KIND_256 || s->kind == KIND_LINEAR8) {
        for (i = 0; i < 256; i++) {
            s->palette[i] = dac_color(v, i);
        }
    } else {
        palette16(v, s->palette);
    }
    if (s->kind == KIND_TEXT) {
        pc_vga_text(v, &s->text);
        s->cursor_at = (v->crtc[0x0A] & 0x20) ? UINT_MAX
                                              : (unsigned)v->crtc[0x0E] << 8 | v->crtc[0x0F];
    }
    s->map_a = ((v->seq[3] >> 3) & 4) | ((v->seq[3] >> 2) & 3);
    s->map_b = ((v->seq[3] >> 2) & 4) | (v->seq[3] & 3);
    s->chars_on = ((f >> 4) & 1) == 0;    /* characters: 16 frames on, 16 off */
    s->cursor_on = ((f >> 3) & 1) == 0;   /* the cursor: 8 and 8 */
}

/* Where a character map is in plane 2 (sequencer register 3 picks two). */
static uint32_t font_base(unsigned map)
{
    static const uint16_t BASE[8] = { 0x0000, 0x4000, 0x8000, 0xC000,
                                      0x2000, 0x6000, 0xA000, 0xE000 };
    return BASE[map & 7];
}

typedef void (*DrawLine)(const PcVga *v, const Span *s, int y, uint32_t *out, int width);

static void draw_none(const PcVga *v, const Span *s, int y, uint32_t *out, int width)
{
    CORE_UNUSED(v);
    CORE_UNUSED(s);
    CORE_UNUSED(y);
    memset(out, 0, (size_t)width * sizeof(uint32_t));
}

/* The dots a text line is moved left by (attribute register 13h): 0-7
 * with 8-dot characters; 8 is none and 0-7 one more with 9-dot ones. */
static unsigned text_pan(const PcVga *v, unsigned char_width)
{
    unsigned pan = v->attr[0x13] & 0x0Fu;
    if (char_width == 9) {
        return pan >= 8 ? 0 : pan + 1;
    }
    return pan & 7u;
}

/* A line of text: rows start at the preset row scan's line (CRTC 08h)
 * and dots at the pel panning, so a row and a column more are reached;
 * below the line compare (the split screen) from address 0, its first
 * row whole, panned unless attribute 10h bit 5 says not. */
static void draw_text(const PcVga *v, const Span *s, int y, uint32_t *out, int width)
{
    const PcVideoText *t = &s->text;
    unsigned char_width = (v->seq[1] & 0x01) ? 8 : 9;
    unsigned wide = (v->seq[1] & 0x08) ? 2 : 1, tall = (v->crtc[9] & 0x80) ? 2 : 1;
    unsigned split = line_compare(v) + 1, base = t->start;
    unsigned text_line = (unsigned)y / tall + (v->crtc[8] & 0x1Fu), row, line, col;
    unsigned skip = text_pan(v, char_width) * wide;
    bool blink = (v->attr[0x10] & 0x08) != 0;
    bool line_graphics = (v->attr[0x10] & 0x04) != 0;
    int x = 0;
    if ((unsigned)y >= split && split < pc_vga_display_lines(v)) {
        base = 0;
        text_line = ((unsigned)y - split) / tall;
        skip = (v->attr[0x10] & 0x20) ? 0 : skip;
    }
    row = text_line / t->char_height;
    line = text_line % t->char_height;
    for (col = 0; row <= t->rows && col <= t->columns && x < width; col++) {
        unsigned at = base + row * t->pitch + col;
        uint8_t ch = pc_vga_plane(v, 0, at << s->shift), a = pc_vga_plane(v, 1, at << s->shift);
        uint32_t fg, bg;
        unsigned bits, dot, map, k;
        map = (a & 0x08) && s->map_a != s->map_b ? s->map_a : s->map_b;
        bits = pc_vga_plane(v, 2, font_base(map) + ch * PC_VGA_GLYPH_BYTES + line);
        fg = s->palette[a & 0x0F];
        bg = s->palette[blink ? (a >> 4) & 7 : a >> 4];
        if (blink && (a & 0x80) && !s->chars_on) {
            bits = 0;
        }
        if (t->mono && (a & 0x77) == 0x01 && line == (v->crtc[0x14] & 0x1Fu)) {
            bits = 0xFF;   /* underline */
        }
        if (at == s->cursor_at && s->cursor_on && line >= t->cursor_start &&
            line <= t->cursor_end) {
            bits = 0x1FF;
        } else if (char_width == 9) {
            bits = bits << 1 | (line_graphics && ch >= 0xC0 && ch <= 0xDF ? bits & 1 : 0);
        } else {
            bits <<= 1;
        }
        for (dot = 0; dot < char_width; dot++) {
            uint32_t c = (bits >> (8 - dot)) & 1 ? fg : bg;
            for (k = 0; k < wide && x < width; k++) {
                if (skip > 0) {
                    skip--;
                } else {
                    out[x++] = c;
                }
            }
        }
    }
    for (; x < width; x++) {
        out[x] = 0;
    }
}

/* Where picture line `y` is in memory: the CRTC address of its first
 * character (from the start address, or from 0 below the line compare: the
 * split screen), and the address bits its scan line substitutes. */
typedef struct LineAddress {
    unsigned base;            /* CRTC address of the line's first character */
    uint32_t keep, set;       /* plane offset = (address << shift) & keep | set */
    bool     panned;          /* pel panning applies */
} LineAddress;

static void line_address(const PcVga *v, unsigned y, LineAddress *out)
{
    unsigned distinct = distinct_scans(v);
    unsigned row = y / distinct, scan = y % distinct;
    unsigned split = line_compare(v) / line_repeat(v) + 1;   /* the first line below the split */
    out->panned = true;
    out->keep = v->plane_mask;
    out->set = 0;
    if (y >= split && line_compare(v) + 1 < pc_vga_display_lines(v)) {
        out->panned = !(v->attr[0x10] & 0x20);
        row = (y - split) / distinct;
        scan = (y - split) % distinct;
        out->base = row * row_pitch(v);
    } else {
        out->base = start_address(v) + row * row_pitch(v);
    }
    if (!(v->crtc[0x17] & 0x01)) {
        out->keep &= ~0x2000u;
        out->set |= (scan & 1u) << 13;
        scan >>= 1;
    }
    if (!(v->crtc[0x17] & 0x02)) {
        out->keep &= ~0x4000u;
        out->set |= (scan & 1u) << 14;
    }
}

/* The plane offset of character `column` of a line. */
CORE_INLINE uint32_t line_offset(const LineAddress *a, unsigned shift, unsigned column)
{
    return (((a->base + column) << shift) & a->keep) | a->set;
}

static void draw_planar(const PcVga *v, const Span *s, int y, uint32_t *out, int width)
{
    unsigned enable = v->attr[0x12] & 0x0F;
    LineAddress a;
    unsigned first, column;
    uint32_t mask = enable * 0x11111111u;
    int x = 0, bit;
    line_address(v, (unsigned)y, &a);
    first = a.panned ? v->attr[0x13] & 0x07u : 0;
    column = first / 8;
    bit = 7 - (int)(first & 7);
    while (x < width) {   /* a byte of each plane: 8 pixels, a nibble each */
        const uint8_t *cell = v->vram + line_offset(&a, s->shift, column++) * 4;
        uint32_t colors = (v->spread[cell[0]] | v->spread[cell[1]] << 1 |
                           v->spread[cell[2]] << 2 | v->spread[cell[3]] << 3) & mask;
        for (; bit >= 0 && x < width; bit--, x++) {
            out[x] = s->palette[(colors >> (bit * 4)) & 0x0F];
        }
        bit = 7;
    }
}

/* The CGA's modes 4 and 5 (graphics register 5 bit 5): each character
 * clock shifts out plane 0's byte and then plane 1's as 2-bit pixels
 * (bits 7-6 first), planes 2 and 3 giving the upper two bits. */
static void draw_cga(const PcVga *v, const Span *s, int y, uint32_t *out, int width)
{
    unsigned enable = v->attr[0x12] & 0x0F;
    LineAddress a;
    unsigned column = 0;
    int x = 0;
    line_address(v, (unsigned)y, &a);
    while (x < width) {
        const uint8_t *cell = v->vram + line_offset(&a, s->shift, column++) * 4;
        unsigned half, pair;
        for (half = 0; half < 2; half++) {
            unsigned low = cell[half], high = cell[2 + half];
            for (pair = 0; pair < 4 && x < width; pair++, x++) {
                unsigned at = 6 - pair * 2;
                unsigned color = ((low >> at) & 3) | ((high >> at) & 3) << 2;
                out[x] = s->palette[color & enable];
            }
        }
    }
}

/* The S3's enhanced modes: memory as bytes, a line from the start
 * address in doublewords and the line offset in 8 bytes (the CRTC
 * address times 4), 1, 2 or 4 bytes a pixel. */
static const uint8_t *linear_line(const PcVga *v, int y, uint32_t *at)
{
    LineAddress a;
    line_address(v, (unsigned)y, &a);
    *at = a.base * 4u;
    return v->vram;
}

/* A line's pixels of `bytes` each through `table` (indexed by the pixel's
 * little-endian value); the line read straight unless it wraps past the
 * end of memory. */
static void draw_pixels(const PcVga *v, int y, uint32_t *out, int width, unsigned bytes,
                        const uint32_t *table)
{
    uint32_t at, mask = v->vram_size - 1;
    const uint8_t *m = linear_line(v, y, &at);
    int x;
    at &= mask;
    if (at + (uint32_t)width * bytes <= v->vram_size) {
        const uint8_t *p = m + at;
        if (bytes == 1) {
            for (x = 0; x < width; x++) {
                out[x] = table[p[x]];
            }
        } else if (bytes == 2) {
            for (x = 0; x < width; x++, p += 2) {
                out[x] = table[p[0] | (unsigned)p[1] << 8];
            }
        } else {
            for (x = 0; x < width; x++, p += 4) {
                out[x] = (uint32_t)p[2] << 16 | (uint32_t)p[1] << 8 | p[0];
            }
        }
        return;
    }
    for (x = 0; x < width; x++, at += bytes) {
        unsigned value = 0, k;
        for (k = 0; k < bytes; k++) {
            value |= (unsigned)m[(at + k) & mask] << (k * 8);
        }
        out[x] = bytes == 4 ? value & 0xFFFFFFu : table[value];
    }
}

static void draw_linear8(const PcVga *v, const Span *s, int y, uint32_t *out, int width)
{
    draw_pixels(v, y, out, width, 1, s->palette);
}

static void draw_linear15(const PcVga *v, const Span *s, int y, uint32_t *out, int width)
{
    CORE_UNUSED(s);
    draw_pixels(v, y, out, width, 2, v->rgb15);
}

static void draw_linear16(const PcVga *v, const Span *s, int y, uint32_t *out, int width)
{
    CORE_UNUSED(s);
    draw_pixels(v, y, out, width, 2, v->rgb16);
}

static void draw_linear32(const PcVga *v, const Span *s, int y, uint32_t *out, int width)
{
    CORE_UNUSED(s);
    draw_pixels(v, y, out, width, 4, NULL);
}

static void draw_256(const PcVga *v, const Span *s, int y, uint32_t *out, int width)
{
    LineAddress a;
    unsigned first;
    int x;
    line_address(v, (unsigned)y, &a);
    first = a.panned ? (v->attr[0x13] & 0x07u) >> 1 : 0;
    for (x = 0; x < width; x++) {
        unsigned px = (unsigned)x + first;
        out[x] = s->palette[v->vram[line_offset(&a, s->shift, px / 4) * 4 + (px & 3)]];
    }
}

static const DrawLine DRAW[] = { draw_none, draw_text, draw_planar, draw_256, draw_cga,
                                 draw_linear8, draw_linear15, draw_linear16, draw_linear32 };

/* Lines [from, to) of the frame, with the registers and memory as now
 * (a PcRasterDraw). */
static void draw_lines(void *device, uint32_t *frame, int width, int from, int to)
{
    const PcVga *v = (const PcVga *)device;
    Span s;
    int y;
    span_init(v, &s);
    for (y = from; y < to; y++) {
        DRAW[s.kind](v, &s, y, frame + (size_t)y * (size_t)width, width);
    }
}

/* ---- The picture ------------------------------------------------------------ */

void pc_vga_picture_size(const PcVga *v, int *width, int *height)
{
    unsigned chars = pc_vga_display_chars(v), lines = pc_vga_display_lines(v);
    switch (kind(v)) {
    case KIND_TEXT: {
        PcVideoText t;
        unsigned char_width = (v->seq[1] & 0x01) ? 8 : 9;
        pc_vga_text(v, &t);
        *width = (int)(t.columns * char_width * ((v->seq[1] & 0x08) ? 2 : 1));
        *height = (int)(t.rows * t.char_height * ((v->crtc[9] & 0x80) ? 2 : 1));
        return;
    }
    case KIND_PLANAR:
    case KIND_CGA:
        *width = (int)(chars * 8);
        *height = (int)(lines / line_repeat(v));
        return;
    case KIND_256:
        *width = (int)(chars * 4);
        *height = (int)(lines / line_repeat(v));
        return;
    case KIND_LINEAR8: case KIND_LINEAR15: case KIND_LINEAR16: case KIND_LINEAR32:
        *width = (int)(chars * 8);   /* 8 pixels a character in every depth */
        *height = (int)(lines / line_repeat(v));
        return;
    default:
        *width = *height = 0;
        return;
    }
}

void pc_vga_catch_up(PcVga *v)
{
    int width, height, y;
    uint64_t frame;
    unsigned line, display = pc_vga_display_lines(v);
    pc_vga_picture_size(v, &width, &height);
    beam(v, &frame, &line);
    y = line >= display ? height : (int)((uint64_t)line * (unsigned)height / display);
    pc_raster_catch_up(&v->raster, width, height, frame, y, draw_lines, v);
}

uint64_t pc_vga_picture_key(const PcVga *v)
{
    uint64_t blink = kind(v) == KIND_TEXT ? (pc_vga_frames(v) >> 3) & 0xFF : 0;
    uint64_t mixed = pc_raster_mixed(&v->raster, pc_vga_frames(v));
    uint64_t direct = v->lfb_on ? pc_vga_frames(v) << 32 : 0;   /* written past the VGA */
    return v->changes ^ blink << 56 ^ mixed << 55 ^ direct;
}

void pc_vga_redraw(PcVga *v)
{
    pc_vga_catch_up(v);
    pc_raster_redraw(&v->raster, draw_lines, v);
}

bool pc_vga_render(PcVga *v, uint32_t *pixels, int stride, int width, int height)
{
    pc_vga_catch_up(v);
    pc_raster_render(&v->raster, draw_lines, v, pixels, stride, width, height);
    return kind(v) != KIND_NONE && v->raster.width > 0;
}
