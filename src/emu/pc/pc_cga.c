/*
 * emu/pc/pc_cga.c - The CGA: its 6845, registers, memory and picture.
 */
#include "emu/pc/pc_cga.h"

#include "emu/pc/pc_font.h"

#include <limits.h>
#include <string.h>

enum {
    MODE_80 = 0x01, MODE_GRAPHICS = 0x02, MODE_BW = 0x04, MODE_VIDEO = 0x08,
    MODE_640 = 0x10, MODE_BLINK = 0x20
};

enum { ST_NO_DISPLAY = 0x01, ST_RETRACE = 0x08 };

/* The RGBI monitor's 16 colours. */
static const uint32_t COLORS[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

void pc_cga_init(PcCga *c, EmuSched *sched, uint64_t master_hz)
{
    unsigned ch;
    memset(c, 0, sizeof(*c));
    c->sched = sched;
    emu_clock_init(&c->clock, 14318180, 1, master_hz);
    for (ch = 0; ch < 256; ch++) {
        pc_font_glyph(ch, 8, c->font + ch * 8);
    }
    pc_cga_reset(c);
}

void pc_cga_fini(PcCga *c)
{
    pc_raster_fini(&c->raster);
}

void pc_cga_reset(PcCga *c)
{
    memset(c->crtc, 0, sizeof(c->crtc));
    c->index = 0;
    c->mode = 0;
    c->color = 0;
    c->changes++;
}

/* ---- Timing --------------------------------------------------------------- */

static unsigned scans(const PcCga *c)
{
    return (c->crtc[9] & 0x1Fu) + 1u;
}

/* Dots of the 14.318 MHz clock per character: 8 in 80-column text, else 16. */
static unsigned char_dots(const PcCga *c)
{
    return (c->mode & (MODE_80 | MODE_GRAPHICS)) == MODE_80 ? 8u : 16u;
}

static unsigned line_dots(const PcCga *c)
{
    return (c->crtc[0] + 1u) * char_dots(c);
}

static unsigned frame_lines(const PcCga *c)
{
    return ((c->crtc[4] & 0x7Fu) + 1u) * scans(c) + (c->crtc[5] & 0x1Fu);
}

static unsigned display_lines(const PcCga *c)
{
    return (c->crtc[6] & 0x7Fu) * scans(c);
}

/* The frame since the start and the scan line the beam is on. */
static void beam(const PcCga *c, uint64_t *frame, unsigned *line)
{
    uint64_t per_line = line_dots(c), per_frame = per_line * frame_lines(c);
    uint64_t dots = emu_clock_ticks(&c->clock, emu_sched_now(c->sched));
    *frame = dots / per_frame;
    *line = (unsigned)(dots % per_frame / per_line);
}

uint64_t pc_cga_frames(const PcCga *c)
{
    uint64_t frame;
    unsigned line;
    beam(c, &frame, &line);
    return frame;
}

static uint8_t status(const PcCga *c)
{
    uint64_t per_line = line_dots(c), per_frame = per_line * frame_lines(c);
    uint64_t at = emu_clock_ticks(&c->clock, emu_sched_now(c->sched)) % per_frame;
    unsigned line = (unsigned)(at / per_line), dot = (unsigned)(at % per_line);
    unsigned vsync = (c->crtc[7] & 0x7Fu) * scans(c);
    uint8_t value = 0;
    if (line >= display_lines(c) || dot >= c->crtc[1] * char_dots(c)) {
        value |= ST_NO_DISPLAY;
    }
    if (line >= vsync && line < vsync + 16) {
        value |= ST_RETRACE;
    }
    return value;
}

/* ---- Text ------------------------------------------------------------------ */

static unsigned start_address(const PcCga *c)
{
    return ((unsigned)(c->crtc[12] & 0x3F) << 8 | c->crtc[13]);
}

bool pc_cga_text(const PcCga *c, PcVideoText *out)
{
    unsigned cursor = (unsigned)(c->crtc[14] & 0x3F) << 8 | c->crtc[15];
    if (c->mode & MODE_GRAPHICS) {
        return false;
    }
    out->columns = c->crtc[1];
    out->rows = c->crtc[6] & 0x7Fu;
    out->char_height = scans(c);
    out->start = start_address(c);
    out->pitch = c->crtc[1];
    out->cursor_start = c->crtc[10] & 0x1F;
    out->cursor_end = c->crtc[11] & 0x1F;
    out->cursor = UINT_MAX;
    if ((c->crtc[10] & 0x60) != 0x20 && cursor >= out->start && out->pitch > 0) {
        out->cursor = cursor - out->start;   /* rows follow each other: pitch = columns */
    }
    out->mono = false;
    return true;
}

void pc_cga_text_cell(const PcCga *c, const PcVideoText *t, unsigned index, uint8_t *ch,
                      uint8_t *attr)
{
    unsigned at = ((t->start + index) * 2u) & (PC_CGA_VRAM_SIZE - 1);
    *ch = c->vram[at];
    *attr = c->vram[at + 1];
}

/* ---- Drawing ---------------------------------------------------------------- */

static void draw_text(const PcCga *c, unsigned row, unsigned scan, uint32_t *out, int width)
{
    PcVideoText t;
    uint64_t frame = pc_cga_frames(c);
    bool chars_on = ((frame >> 4) & 1) == 0, cursor_on = ((frame >> 3) & 1) == 0;
    unsigned wide = (c->mode & MODE_80) ? 1 : 2, col, dot, k;
    int x = 0;
    pc_cga_text(c, &t);
    for (col = 0; col < t.columns && x < width; col++) {
        unsigned index = row * t.columns + col;
        uint8_t ch, a;
        unsigned bits;
        uint32_t fg, bg;
        pc_cga_text_cell(c, &t, index, &ch, &a);
        bits = scan < 8 ? c->font[ch * 8 + scan] : 0;
        fg = COLORS[a & 0x0F];
        bg = COLORS[(c->mode & MODE_BLINK) ? (a >> 4) & 7 : a >> 4];
        if ((c->mode & MODE_BLINK) && (a & 0x80) && !chars_on) {
            bits = 0;
        }
        if (index == t.cursor && cursor_on && scan >= t.cursor_start && scan <= t.cursor_end) {
            bits = 0xFF;
        }
        for (dot = 0; dot < 8; dot++) {
            uint32_t color = (bits >> (7 - dot)) & 1 ? fg : bg;
            for (k = 0; k < wide && x < width; k++) {
                out[x++] = color;
            }
        }
    }
    for (; x < width; x++) {
        out[x] = 0;
    }
}

/* Graphics: two bytes a character, scan line bit 0 as address bit 13. */
static void draw_graphics(const PcCga *c, unsigned row, unsigned scan, uint32_t *out,
                          int width)
{
    unsigned base = start_address(c) + row * c->crtc[1], i;
    unsigned bank = (scan & 1u) << 13;
    uint32_t palette[4];
    int x = 0;
    if (c->mode & MODE_640) {
        palette[0] = COLORS[0];
        palette[1] = COLORS[c->color & 0x0F];
    } else {
        static const uint8_t SETS[3][3] = { { 2, 4, 6 }, { 3, 5, 7 }, { 3, 4, 7 } };
        unsigned set = (c->mode & MODE_BW) ? 2 : (c->color >> 5) & 1;
        unsigned bright = (c->color & 0x10) ? 8 : 0;
        palette[0] = COLORS[c->color & 0x0F];
        for (i = 0; i < 3; i++) {
            palette[i + 1] = COLORS[SETS[set][i] + bright];
        }
    }
    for (i = 0; x < width; i++) {
        uint8_t byte = c->vram[(((base * 2u + i) & 0x1FFFu) | bank)];
        int dot;
        if (c->mode & MODE_640) {
            for (dot = 7; dot >= 0 && x < width; dot--) {
                out[x++] = palette[(byte >> dot) & 1];
            }
        } else {
            for (dot = 6; dot >= 0 && x < width; dot -= 2) {
                out[x++] = palette[(byte >> dot) & 3];
            }
        }
    }
}

/* Lines [from, to) of the frame (a PcRasterDraw). */
static void draw_lines(void *device, uint32_t *frame, int width, int from, int to)
{
    const PcCga *c = (const PcCga *)device;
    unsigned per_row = scans(c);
    int y;
    for (y = from; y < to; y++) {
        uint32_t *out = frame + (size_t)y * (size_t)width;
        unsigned row = (unsigned)y / per_row, scan = (unsigned)y % per_row;
        if (!(c->mode & MODE_VIDEO)) {
            memset(out, 0, (size_t)width * sizeof(uint32_t));
        } else if (c->mode & MODE_GRAPHICS) {
            draw_graphics(c, row, scan, out, width);
        } else {
            draw_text(c, row, scan, out, width);
        }
    }
}

/* ---- The picture ------------------------------------------------------------ */

void pc_cga_picture_size(const PcCga *c, int *width, int *height)
{
    unsigned chars = c->crtc[1];
    if (c->mode & MODE_GRAPHICS) {
        *width = (int)(chars * ((c->mode & MODE_640) ? 16u : 8u));
    } else {
        *width = (int)(chars * ((c->mode & MODE_80) ? 8u : 16u));
    }
    *height = (int)display_lines(c);
    if (*width == 0 || *height == 0) {
        *width = *height = 0;
    }
}

static void catch_up(PcCga *c)
{
    int width, height;
    uint64_t frame;
    unsigned line;
    pc_cga_picture_size(c, &width, &height);
    beam(c, &frame, &line);
    pc_raster_catch_up(&c->raster, width, height, frame, (int)line, draw_lines, c);
}

uint64_t pc_cga_picture_key(const PcCga *c)
{
    uint64_t frames = pc_cga_frames(c);
    uint64_t blink = (c->mode & MODE_GRAPHICS) ? 0 : (frames >> 3) & 0xFF;
    return c->changes ^ blink << 56 ^ (uint64_t)pc_raster_mixed(&c->raster, frames) << 55;
}

void pc_cga_redraw(PcCga *c)
{
    catch_up(c);
    pc_raster_redraw(&c->raster, draw_lines, c);
}

bool pc_cga_render(PcCga *c, uint32_t *pixels, int stride, int width, int height)
{
    catch_up(c);
    pc_raster_render(&c->raster, draw_lines, c, pixels, stride, width, height);
    return (c->mode & MODE_VIDEO) && c->raster.width > 0;
}

/* ---- Ports ------------------------------------------------------------------ */

void pc_cga_write(PcCga *c, uint16_t port, uint8_t value)
{
    unsigned reg = port & 0x0F;
    if (reg < 8 && !(reg & 1)) {
        c->index = value & 0x1F;   /* 3D0h-3D7h: the 6845, its ports seen four times */
        return;
    }
    if (reg >= 10 || (reg < 8 && c->index >= sizeof(c->crtc))) {
        return;                    /* status, light pen, absent registers */
    }
    catch_up(c);
    c->changes++;
    if (reg < 8) {
        c->crtc[c->index] = value;
    } else if (reg == 8) {
        c->mode = value & 0x3F;
    } else {
        c->color = value & 0x3F;
    }
}

uint8_t pc_cga_read(PcCga *c, uint16_t port, bool take)
{
    unsigned reg = port & 0x0F;
    CORE_UNUSED(take);
    if (reg < 8 && (reg & 1)) {
        return c->index >= 12 && c->index <= 17 ? c->crtc[c->index] : 0;
    }
    return reg == 10 ? status(c) : 0xFF;
}
