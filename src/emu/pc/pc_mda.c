/*
 * emu/pc/pc_mda.c - The MDA and the Hercules card: registers, memory and
 * picture.
 */
#include "emu/pc/pc_mda.h"

#include "emu/pc/pc_font.h"

#include <string.h>

enum { MODE_GRAPHICS = 0x02, MODE_VIDEO = 0x08, MODE_BLINK = 0x20, MODE_PAGE = 0x80 };
enum { CONFIG_GRAPHICS = 0x01, CONFIG_PAGE = 0x02 };
enum { ST_HSYNC = 0x01, ST_NO_VRETRACE = 0x80 };

/* The monochrome signal's levels: off, normal, bright. */
static const uint32_t LEVELS[3] = { 0x000000, 0xAAAAAA, 0xFFFFFF };

#define UNDERLINE_SCAN 12u

void pc_mda_init(PcMda *d, EmuSched *sched, uint64_t master_hz)
{
    unsigned ch;
    memset(d, 0, sizeof(*d));
    pc_6845_init(&d->crtc, sched, 16257000, master_hz);
    for (ch = 0; ch < 256; ch++) {
        pc_font_glyph(ch, 14, d->font + ch * 14);
    }
    pc_mda_reset(d, false);
}

void pc_mda_fini(PcMda *d)
{
    pc_raster_fini(&d->raster);
}

/* The mode register: a character is 9 dots in text, 16 in graphics. */
static void set_mode(PcMda *d, uint8_t mode)
{
    d->mode = mode;
    d->crtc.char_dots = (mode & MODE_GRAPHICS) ? 16u : 9u;
}

void pc_mda_reset(PcMda *d, bool hercules)
{
    pc_6845_reset(&d->crtc);
    d->hercules = hercules;
    d->config = 0;
    set_mode(d, 0);
    d->changes++;
}

/* ---- Timing ----------------------------------------------------------------- */

uint64_t pc_mda_frames(const PcMda *d)
{
    uint64_t frame;
    unsigned line, dot;
    pc_6845_beam(&d->crtc, 0, &frame, &line, &dot);
    return frame;
}

static uint8_t status(const PcMda *d)
{
    unsigned beam_at = pc_6845_status(&d->crtc);
    uint8_t value = (beam_at & PC_6845_HSYNC) ? ST_HSYNC : 0;
    if (!d->hercules) {
        return (uint8_t)(value | 0xF0);
    }
    return (uint8_t)(value | ((beam_at & PC_6845_VSYNC) ? 0 : ST_NO_VRETRACE));
}

/* ---- Text ------------------------------------------------------------------- */

bool pc_mda_text(const PcMda *d, PcVideoText *out)
{
    if (d->mode & MODE_GRAPHICS) {
        return false;
    }
    pc_6845_text(&d->crtc, out);
    out->mono = true;
    return true;
}

void pc_mda_text_cell(const PcMda *d, const PcVideoText *t, unsigned index, uint8_t *ch,
                      uint8_t *attr)
{
    unsigned mask = d->hercules ? 0x7FFFu : 0x0FFFu;
    unsigned at = ((t->start + index) * 2u) & mask;
    *ch = d->vram[at];
    *attr = d->vram[(at + 1) & mask];
}

/* ---- Drawing ---------------------------------------------------------------- */

/* An attribute's levels: foreground and background (0 off, 1 normal,
 * 2 bright), whether it is underlined and blinks. */
static void attribute(const PcMda *d, uint8_t a, unsigned *fg, unsigned *bg, bool *underline,
                      bool *blinks)
{
    bool blink_mode = (d->mode & MODE_BLINK) != 0;
    *blinks = blink_mode && (a & 0x80);
    *underline = false;
    if ((a & 0x77) == 0x00) {
        *fg = *bg = 0;                                   /* invisible */
    } else if ((a & 0x77) == 0x70) {
        *fg = 0;                                         /* reverse */
        *bg = (!blink_mode && (a & 0x80)) ? 2u : 1u;
    } else {
        *fg = (a & 0x08) ? 2u : 1u;
        *bg = 0;
        *underline = (a & 0x07) == 0x01;
    }
}

static void draw_text(const PcMda *d, unsigned y, uint32_t *out, int width)
{
    PcVideoText t;
    uint64_t frame = pc_mda_frames(d);
    bool chars_on = ((frame >> 4) & 1) == 0, cursor_on = pc_6845_cursor_on(&d->crtc, frame);
    unsigned col, dot, row, scan;
    int x = 0;
    pc_mda_text(d, &t);
    row = y / t.char_height;
    scan = y % t.char_height;
    for (col = 0; col < t.columns && x + 9 <= width; col++) {
        unsigned index = row * t.columns + col, fg, bg, bits;
        uint8_t ch, a;
        bool underline, blinks;
        pc_mda_text_cell(d, &t, index, &ch, &a);
        attribute(d, a, &fg, &bg, &underline, &blinks);
        bits = scan < 14 ? (unsigned)d->font[ch * 14 + scan] << 1 : 0;
        if (ch >= 0xC0 && ch <= 0xDF) {
            bits |= (bits >> 1) & 1;   /* the line characters reach the next */
        }
        if (underline && scan == UNDERLINE_SCAN) {
            bits = 0x1FF;
        }
        if (blinks && !chars_on) {
            bits = 0;
        }
        if (index == t.cursor && cursor_on && scan >= t.cursor_start && scan <= t.cursor_end) {
            bits = 0x1FF;
            fg = fg != 0 ? fg : 1u;
        }
        for (dot = 0; dot < 9; dot++) {
            out[x++] = LEVELS[((bits >> (8 - dot)) & 1) ? fg : bg];
        }
    }
}

/* Hercules graphics: two bytes a character, the scan line's two low bits
 * as address bits 13 and 14, in the page shown. */
static void draw_graphics(const PcMda *d, unsigned y, uint32_t *out, int width)
{
    unsigned scans = pc_6845_scans(&d->crtc), columns = pc_6845_columns(&d->crtc);
    unsigned base = pc_6845_start(&d->crtc) * 2u + y / scans * columns * 2u, i;
    unsigned bank = (y % scans & 3u) << 13, page = (d->mode & MODE_PAGE) ? 0x8000u : 0;
    int x = 0;
    for (i = 0; i < columns * 2u && x + 8 <= width; i++) {
        uint8_t byte = d->vram[page | bank | ((base + i) & 0x1FFFu)];
        int dot;
        for (dot = 7; dot >= 0; dot--) {
            out[x++] = LEVELS[(byte >> dot) & 1];
        }
    }
}

static void draw_lines(void *device, uint32_t *frame, int width, int from, int to)
{
    const PcMda *d = (const PcMda *)device;
    int y;
    for (y = from; y < to; y++) {
        uint32_t *out = frame + (size_t)y * (size_t)width;
        memset(out, 0, (size_t)width * sizeof(uint32_t));
        if (!(d->mode & MODE_VIDEO)) {
            continue;
        }
        if (d->mode & MODE_GRAPHICS) {
            draw_graphics(d, (unsigned)y, out, width);
        } else {
            draw_text(d, (unsigned)y, out, width);
        }
    }
}

/* ---- The picture ------------------------------------------------------------ */

void pc_mda_picture_size(const PcMda *d, int *width, int *height)
{
    *width = (int)pc_6845_display_dots(&d->crtc);
    *height = (int)pc_6845_display_lines(&d->crtc);
    if (*width == 0 || *height == 0) {
        *width = *height = 0;
    }
}

static void catch_up(PcMda *d)
{
    int width, height;
    uint64_t frame;
    unsigned line, dot;
    pc_mda_picture_size(d, &width, &height);
    pc_6845_beam(&d->crtc, 0, &frame, &line, &dot);
    pc_raster_catch_up(&d->raster, width, height, frame, (int)line, draw_lines, d);
}

uint64_t pc_mda_picture_key(const PcMda *d)
{
    uint64_t frames = pc_mda_frames(d);
    uint64_t blink = (d->mode & MODE_GRAPHICS) ? 0 : (frames >> 3) & 0xFF;
    return d->changes ^ blink << 56 ^ (uint64_t)pc_raster_mixed(&d->raster, frames) << 55;
}

void pc_mda_redraw(PcMda *d)
{
    catch_up(d);
    pc_raster_redraw(&d->raster, draw_lines, d);
}

bool pc_mda_render(PcMda *d, uint32_t *pixels, int stride, int width, int height)
{
    catch_up(d);
    pc_raster_render(&d->raster, draw_lines, d, pixels, stride, width, height);
    return (d->mode & MODE_VIDEO) && d->raster.width > 0;
}

/* ---- Ports ------------------------------------------------------------------ */

void pc_mda_write(PcMda *d, uint16_t port, uint8_t value)
{
    unsigned reg = port & 0x0F;
    if (reg < 8 && !(reg & 1)) {
        pc_6845_select(&d->crtc, value);
        return;
    }
    if (reg == 0x0F) {
        if (d->hercules) {
            d->config = value & (CONFIG_GRAPHICS | CONFIG_PAGE);
        }
        return;
    }
    if ((reg < 8 && !pc_6845_present(&d->crtc)) || (reg != 8 && reg >= 8)) {
        return;   /* absent registers, status, light pen */
    }
    catch_up(d);
    d->changes++;
    if (reg < 8) {
        pc_6845_write(&d->crtc, value);
        return;
    }
    if (!d->hercules || !(d->config & CONFIG_GRAPHICS)) {
        value &= (uint8_t)~MODE_GRAPHICS;
    }
    if (!d->hercules || !(d->config & CONFIG_PAGE)) {
        value &= (uint8_t)~MODE_PAGE;
    }
    set_mode(d, value);
}

uint8_t pc_mda_read(PcMda *d, uint16_t port, bool take)
{
    unsigned reg = port & 0x0F;
    CORE_UNUSED(take);
    if (reg < 8 && (reg & 1)) {
        return pc_6845_read(&d->crtc);
    }
    return reg == 10 ? status(d) : 0xFF;
}
