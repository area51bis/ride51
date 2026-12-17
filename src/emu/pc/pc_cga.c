/*
 * emu/pc/pc_cga.c - The CGA: its registers, memory and picture.
 */
#include "emu/pc/pc_cga.h"

#include "emu/pc/pc_font.h"

#include <string.h>

enum {
    MODE_80 = 0x01, MODE_GRAPHICS = 0x02, MODE_BW = 0x04, MODE_VIDEO = 0x08,
    MODE_640 = 0x10, MODE_BLINK = 0x20
};

enum { ST_NO_DISPLAY = 0x01, ST_RETRACE = 0x08 };

/* The RGBI monitor's 16 colors. */
static const uint32_t COLORS[16] = {
    0x000000, 0x0000AA, 0x00AA00, 0x00AAAA, 0xAA0000, 0xAA00AA, 0xAA5500, 0xAAAAAA,
    0x555555, 0x5555FF, 0x55FF55, 0x55FFFF, 0xFF5555, 0xFF55FF, 0xFFFF55, 0xFFFFFF,
};

void pc_cga_init(PcCga *c, EmuSched *sched, uint64_t master_hz)
{
    unsigned ch;
    memset(c, 0, sizeof(*c));
    pc_6845_init(&c->crtc, sched, 14318180, master_hz);
    for (ch = 0; ch < 256; ch++) {
        pc_font_glyph(ch, 8, c->font + ch * 8);
    }
    pc_composite_init(&c->composite[0], false);
    pc_composite_init(&c->composite[1], true);
    pc_cga_reset(c);
}

void pc_cga_fini(PcCga *c)
{
    pc_raster_fini(&c->raster);
}

/* What the mode register chooses besides the picture: a character's dots
 * (8 in 80-column text, else 16) and whether accesses snow. */
static void set_mode(PcCga *c, uint8_t mode)
{
    bool text80 = (mode & (MODE_80 | MODE_GRAPHICS)) == MODE_80;
    c->mode = mode;
    c->crtc.char_dots = text80 ? 8u : 16u;
    c->snowy = text80;
}

void pc_cga_reset(PcCga *c)
{
    pc_6845_reset(&c->crtc);
    set_mode(c, 0);
    c->color = 0;
    c->snow_count = 0;
    c->changes++;
}

void pc_cga_set_monitor(PcCga *c, PcVideoMonitor monitor)
{
    c->monitor = monitor;
    c->changes++;
}

/* ---- Timing --------------------------------------------------------------- */

static void beam(const PcCga *c, uint64_t *frame, unsigned *y, unsigned *dot)
{
    pc_6845_beam(&c->crtc, PC_CGA_BORDER_Y, frame, y, dot);
}

uint64_t pc_cga_frames(const PcCga *c)
{
    uint64_t frame;
    unsigned y, dot;
    beam(c, &frame, &y, &dot);
    return frame;
}

static uint8_t status(const PcCga *c)
{
    unsigned beam_at = pc_6845_status(&c->crtc);
    return (uint8_t)(((beam_at & PC_6845_BLANK) ? ST_NO_DISPLAY : 0) |
                     ((beam_at & PC_6845_VSYNC) ? ST_RETRACE : 0));
}

/* ---- Text ------------------------------------------------------------------ */

bool pc_cga_text(const PcCga *c, PcVideoText *out)
{
    if (c->mode & MODE_GRAPHICS) {
        return false;
    }
    pc_6845_text(&c->crtc, out);
    return true;
}

void pc_cga_text_cell(const PcCga *c, const PcVideoText *t, unsigned index, uint8_t *ch,
                      uint8_t *attr)
{
    unsigned at = ((t->start + index) * 2u) & (PC_CGA_VRAM_SIZE - 1);
    *ch = c->vram[at];
    *attr = c->vram[at + 1];
}

/* ---- Snow ------------------------------------------------------------------ */

static void catch_up(PcCga *c);

void pc_cga_snow(PcCga *c, uint8_t byte)
{
    uint64_t frame;
    unsigned y, dot, line;
    PcCgaSnow *s;
    c->changes++;
    beam(c, &frame, &y, &dot);
    line = y - PC_CGA_BORDER_Y;
    if (y < PC_CGA_BORDER_Y || line >= pc_6845_display_lines(&c->crtc) ||
        dot >= pc_6845_display_dots(&c->crtc)) {
        return;   /* the beam off the characters: nothing fetched */
    }
    if (frame != c->snow_frame) {
        catch_up(c);   /* the frame before drawn with its snow, then it goes */
        c->snow_frame = frame;
        c->snow_count = 0;
    }
    if (c->snow_count < PC_CGA_MAX_SNOW) {
        s = &c->snow[c->snow_count++];
        s->y = (uint16_t)y;
        s->column = (uint8_t)(dot / c->crtc.char_dots);
        s->byte = byte;
    }
}

/* ---- Drawing ---------------------------------------------------------------- */

/* Text line `line` of the characters into `out` (a dot each), with the
 * snow of `snow[0..count)` (this line's). */
static void draw_text(const PcCga *c, unsigned line, const PcCgaSnow *snow, unsigned count,
                      uint8_t *out)
{
    PcVideoText t;
    uint64_t frame = pc_cga_frames(c);
    bool chars_on = ((frame >> 4) & 1) == 0, cursor_on = pc_6845_cursor_on(&c->crtc, frame);
    unsigned wide = c->crtc.char_dots / 8u, col, dot, k, row, scan, x = 0;
    pc_cga_text(c, &t);
    row = line / t.char_height;
    scan = line % t.char_height;
    for (col = 0; col < t.columns; col++) {
        unsigned index = row * t.columns + col;
        uint8_t ch, a;
        unsigned bits, fg, bg;
        pc_cga_text_cell(c, &t, index, &ch, &a);
        for (k = 0; k < count; k++) {
            if (snow[k].column == col) {
                ch = a = snow[k].byte;
            }
        }
        bits = scan < 8 ? c->font[ch * 8 + scan] : 0;
        fg = a & 0x0Fu;
        bg = (c->mode & MODE_BLINK) ? (a >> 4) & 7u : a >> 4;
        if ((c->mode & MODE_BLINK) && (a & 0x80) && !chars_on) {
            bits = 0;
        }
        if (index == t.cursor && cursor_on && scan >= t.cursor_start && scan <= t.cursor_end) {
            bits = 0xFF;
        }
        for (dot = 0; dot < 8; dot++) {
            uint8_t color = (uint8_t)(((bits >> (7 - dot)) & 1) ? fg : bg);
            for (k = 0; k < wide; k++) {
                out[x++] = color;
            }
        }
    }
}

/* Graphics: two bytes a character, scan line bit 0 as address bit 13. */
static void draw_graphics(const PcCga *c, unsigned line, uint8_t *out)
{
    unsigned scans = pc_6845_scans(&c->crtc), columns = pc_6845_columns(&c->crtc);
    unsigned base = pc_6845_start(&c->crtc) + line / scans * columns, i, x = 0;
    unsigned bank = (line % scans & 1u) << 13;
    uint8_t palette[4];
    if (c->mode & MODE_640) {
        palette[0] = 0;
        palette[1] = c->color & 0x0F;
    } else {
        static const uint8_t SETS[3][3] = { { 2, 4, 6 }, { 3, 5, 7 }, { 3, 4, 7 } };
        unsigned set = (c->mode & MODE_BW) ? 2 : (c->color >> 5) & 1;
        unsigned bright = (c->color & 0x10) ? 8 : 0;
        palette[0] = c->color & 0x0F;
        for (i = 0; i < 3; i++) {
            palette[i + 1] = (uint8_t)(SETS[set][i] + bright);
        }
    }
    for (i = 0; i < columns * 2u; i++) {
        uint8_t byte = c->vram[(((base * 2u + i) & 0x1FFFu) | bank)];
        int dot;
        if (c->mode & MODE_640) {
            for (dot = 7; dot >= 0; dot--) {
                out[x++] = palette[(byte >> dot) & 1];
            }
        } else {
            for (dot = 6; dot >= 0; dot -= 2) {
                out[x] = out[x + 1] = palette[(byte >> dot) & 3];
                x += 2;
            }
        }
    }
}

/* The border's color: the color select's, black in 640x200. */
static uint8_t border(const PcCga *c)
{
    return (c->mode & (MODE_GRAPHICS | MODE_640)) == (MODE_GRAPHICS | MODE_640)
               ? 0 : c->color & 0x0F;
}

/* Whether a composite set sees the color burst: not with mode bit 2;
 * in 80-column text the card's horizontal sync, counted in its short
 * characters, is too short to carry it (reenigne) unless it is 16
 * characters or the border is color 6, the burst's own phase. Without
 * it the set shows grey. */
static bool burst(const PcCga *c)
{
    bool text80 = (c->mode & (MODE_80 | MODE_GRAPHICS)) == MODE_80;
    if (c->mode & MODE_BW) {
        return false;
    }
    return !text80 || (c->crtc.reg[3] & 0x0F) == 0 || (border(c) & 7) == 6;
}

/* The line's colors as the monitor shows them. */
static void show(PcCga *c, const uint8_t *dots, int width, uint32_t *out)
{
    int x;
    if (c->monitor == PC_VIDEO_MONITOR_RGB) {
        for (x = 0; x < width; x++) {
            out[x] = COLORS[dots[x]];
        }
        return;
    }
    pc_composite_line(&c->composite[c->monitor == PC_VIDEO_MONITOR_COMPOSITE_NEW], dots,
                      width, burst(c), out);
}

/* Mode bit 2 takes the chroma away from the composite signal: colors 1-6
 * are grey 7 (9-14 white), as black and white sets show them. */
static void without_chroma(uint8_t *dots, int width)
{
    int x;
    for (x = 0; x < width; x++) {
        if ((dots[x] & 7) != 0) {
            dots[x] |= 7;
        }
    }
}

/* Lines [from, to) of the frame (a PcRasterDraw). */
static void draw_lines(void *device, uint32_t *frame, int width, int from, int to)
{
    PcCga *c = (PcCga *)device;
    unsigned display = pc_6845_display_lines(&c->crtc), active = pc_6845_display_dots(&c->crtc);
    unsigned snow = 0, count, snow_count = c->raster.index == c->snow_frame ? c->snow_count : 0;
    int y;
    while (snow < snow_count && c->snow[snow].y < from) {
        snow++;
    }
    for (y = from; y < to; y++) {
        unsigned line = (unsigned)y - PC_CGA_BORDER_Y;
        uint8_t *dots = c->dots;
        memset(dots, border(c), (size_t)width);
        for (count = 0; snow + count < snow_count && c->snow[snow + count].y == y; count++) {
        }
        if ((unsigned)y >= PC_CGA_BORDER_Y && line < display &&
            PC_CGA_BORDER_X + active <= (unsigned)width) {
            uint8_t *at = dots + PC_CGA_BORDER_X;
            if (!(c->mode & MODE_VIDEO)) {
                memset(at, 0, active);
            } else if (c->mode & MODE_GRAPHICS) {
                draw_graphics(c, line, at);
                if ((c->mode & MODE_640) && c->monitor != PC_VIDEO_MONITOR_RGB) {
                    memmove(at - 1, at, active);   /* a dot ahead of the carrier */
                    at[active - 1] = 0;
                }
            } else {
                draw_text(c, line, c->snow + snow, count, at);
            }
        }
        snow += count;
        if ((c->mode & MODE_BW) && c->monitor != PC_VIDEO_MONITOR_RGB) {
            without_chroma(dots, width);
        }
        show(c, dots, width, frame + (size_t)y * (size_t)width);
    }
}

/* ---- The picture ------------------------------------------------------------ */

void pc_cga_picture_size(const PcCga *c, int *width, int *height)
{
    unsigned dots = pc_6845_display_dots(&c->crtc), lines = pc_6845_display_lines(&c->crtc);
    if (dots == 0 || lines == 0) {
        *width = *height = 0;
        return;
    }
    *width = (int)(dots + 2u * PC_CGA_BORDER_X);
    *height = (int)(lines + 2u * PC_CGA_BORDER_Y);
}

static void catch_up(PcCga *c)
{
    int width, height;
    uint64_t frame;
    unsigned y, dot;
    pc_cga_picture_size(c, &width, &height);
    beam(c, &frame, &y, &dot);
    pc_raster_catch_up(&c->raster, width, height, frame, (int)y < height ? (int)y : height,
                       draw_lines, c);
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
    return c->raster.width > 0;
}

/* ---- Ports ------------------------------------------------------------------ */

void pc_cga_write(PcCga *c, uint16_t port, uint8_t value)
{
    unsigned reg = port & 0x0F;
    if (reg < 8 && !(reg & 1)) {
        pc_6845_select(&c->crtc, value);   /* 3D0h-3D7h: the 6845, its ports seen four times */
        return;
    }
    if (reg >= 10 || (reg < 8 && !pc_6845_present(&c->crtc))) {
        return;                             /* status, light pen, absent registers */
    }
    catch_up(c);
    c->changes++;
    if (reg < 8) {
        pc_6845_write(&c->crtc, value);
    } else if (reg == 8) {
        set_mode(c, value & 0x3F);
    } else {
        c->color = value & 0x3F;
    }
}

uint8_t pc_cga_read(PcCga *c, uint16_t port, bool take)
{
    unsigned reg = port & 0x0F;
    CORE_UNUSED(take);
    if (reg < 8 && (reg & 1)) {
        return pc_6845_read(&c->crtc);
    }
    return reg == 10 ? status(c) : 0xFF;
}
