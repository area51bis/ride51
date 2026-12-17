/*
 * emu/pc/pc_6845.c - The 6845's timing and what its registers describe.
 */
#include "emu/pc/pc_6845.h"

#include <limits.h>
#include <string.h>

void pc_6845_init(Pc6845 *c, EmuSched *sched, uint64_t dot_hz, uint64_t master_hz)
{
    memset(c, 0, sizeof(*c));
    c->sched = sched;
    c->char_dots = 8;
    emu_clock_init(&c->clock, dot_hz, 1, master_hz);
}

void pc_6845_reset(Pc6845 *c)
{
    memset(c->reg, 0, sizeof(c->reg));
    c->index = 0;
}

unsigned pc_6845_frame_lines(const Pc6845 *c)
{
    return ((c->reg[4] & 0x7Fu) + 1u) * pc_6845_scans(c) + (c->reg[5] & 0x1Fu);
}

static unsigned line_dots(const Pc6845 *c)
{
    return (c->reg[0] + 1u) * c->char_dots;
}

/* Dots since the frame's start (the first displayed line) and the
 * frame's length in dots. */
static uint64_t frame_dots(const Pc6845 *c, uint64_t *per_frame)
{
    *per_frame = (uint64_t)line_dots(c) * pc_6845_frame_lines(c);
    return emu_clock_ticks(&c->clock, emu_sched_now(c->sched));
}

void pc_6845_beam(const Pc6845 *c, unsigned lead, uint64_t *frame, unsigned *line,
                  unsigned *dot)
{
    uint64_t per_frame, dots = frame_dots(c, &per_frame) + (uint64_t)lead * line_dots(c);
    uint64_t at = dots % per_frame;
    *frame = dots / per_frame;
    *line = (unsigned)(at / line_dots(c));
    *dot = (unsigned)(at % line_dots(c));
}

unsigned pc_6845_status(const Pc6845 *c)
{
    unsigned line, dot, column, vsync = (c->reg[7] & 0x7Fu) * pc_6845_scans(c);
    unsigned hsync_width = (c->reg[3] & 0x0Fu) != 0 ? c->reg[3] & 0x0Fu : 16u;
    unsigned value = 0;
    uint64_t frame;
    pc_6845_beam(c, 0, &frame, &line, &dot);
    column = dot / c->char_dots;
    if (line >= pc_6845_display_lines(c) || column >= c->reg[1]) {
        value |= PC_6845_BLANK;
    }
    if (column >= c->reg[2] && column < c->reg[2] + hsync_width) {
        value |= PC_6845_HSYNC;
    }
    if (line >= vsync && line < vsync + 16) {
        value |= PC_6845_VSYNC;
    }
    return value;
}

void pc_6845_text(const Pc6845 *c, PcVideoText *out)
{
    unsigned cursor = (unsigned)(c->reg[14] & 0x3F) << 8 | c->reg[15];
    out->columns = c->reg[1];
    out->rows = c->reg[6] & 0x7Fu;
    out->char_height = pc_6845_scans(c);
    out->start = pc_6845_start(c);
    out->pitch = c->reg[1];
    out->cursor_start = c->reg[10] & 0x1F;
    out->cursor_end = c->reg[11] & 0x1F;
    out->cursor = UINT_MAX;
    if ((c->reg[10] & 0x60) != 0x20 && cursor >= out->start && out->pitch > 0) {
        out->cursor = cursor - out->start;   /* rows follow each other: pitch = columns */
    }
    out->mono = false;
}

bool pc_6845_cursor_on(const Pc6845 *c, uint64_t frame)
{
    unsigned blink = (c->reg[10] & 0x60) == 0x60 ? 4u : 3u;   /* 32 or 16 frames */
    return ((frame >> blink) & 1) == 0;
}
