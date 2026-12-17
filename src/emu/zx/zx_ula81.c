/*
 * emu/zx/zx_ula81.c - The ZX81's ULA (see zx_ula81.h).
 *
 * As MAME's and EightyOne's sources and Wilf Rigter's notes on the ZX81's
 * display describe it. Where the picture lies: the ROM's display (SLOW,
 * 50 Hz, a margin of 55 lines) has its first character line at the TV's
 * line 56, its first character's pattern at x = 80 (6.5 MHz pixels from the
 * line's start); it is put where the Spectrum's screen is (48 pixels, 48
 * lines in).
 */
#include "emu/zx/zx_ula81.h"

#include <string.h>

#define HSYNC_LENGTH (ZX81_LINE_TSTATES - ZX81_HSYNC_START)
#define TV_WIDTH     (2 * ZX81_HSYNC_START)   /* pixels from a line's start to its HSYNC */

/* The picture's first pixel and line in the TV's (6.5 MHz pixels). */
#define PICTURE_X 32
#define PICTURE_Y 8

/* The pattern's first pixel: the refresh (T3), 2 T-states into the M1. */
#define PATTERN_DELAY 2

/* Line `tv_line` of the TV as a row of the picture, or NULL off it. */
static uint8_t *row_of(const ZxUla81 *ula, unsigned tv_line)
{
    int row = (int)tv_line - PICTURE_Y;
    return row >= 0 && row < ZX_PICTURE_HEIGHT ? ula->pixels[row] : NULL;
}

/* The TV's x at `t` in the current line. */
static int32_t tv_x(const ZxUla81 *ula, int32_t t)
{
    return 2 * (t - ula->line_start);
}

/* Fills the current line from the TV's x `from` to its end. */
static void fill_line(const ZxUla81 *ula, int32_t from, uint8_t color)
{
    uint8_t *row = row_of(ula, ula->tv_line);
    int32_t x = from - PICTURE_X, end = TV_WIDTH - PICTURE_X;
    if (row == NULL) {
        return;
    }
    x = x < 0 ? 0 : x;
    end = end > ZX_PICTURE_WIDTH ? ZX_PICTURE_WIDTH : end;
    if (x < end) {
        memset(row + x, color, (size_t)(end - x));
    }
    if (end < ZX_PICTURE_WIDTH && end >= 0) {
        memset(row + end, ZX81_INK, (size_t)(ZX_PICTURE_WIDTH - end));   /* HSYNC: black */
    }
}

/* A TV frame ends at `t`, its first line's x = 0 at `origin`: the lines
 * the last one did not reach are black. */
static void end_frame(ZxUla81 *ula, int32_t t, int32_t origin)
{
    unsigned line;
    for (line = ula->tv_line + 1u; line < ZX_PICTURE_HEIGHT + PICTURE_Y; line++) {
        uint8_t *row = row_of(ula, line);
        if (row != NULL) {
            memset(row, ZX81_INK, ZX_PICTURE_WIDTH);
        }
    }
    ula->frame_done = true;
    ula->frame_end = t;
    ula->frame_start = t;
    ula->tv_line = 0;
    ula->line_start = origin;
    fill_line(ula, 0, ula->vsync ? ZX81_INK : ZX81_PAPER);
}

/* The TV starts a line at `t` (an HSYNC pulse starts, x = 0 where it ends
 * at `origin`; or a short VSYNC ends), or a frame when it has run free too
 * long. */
static void new_line(ZxUla81 *ula, int32_t t, int32_t origin)
{
    if (ula->tv_line + 1u >= ZX81_TV_LINES) {
        end_frame(ula, t, origin);
        return;
    }
    ula->tv_line++;
    ula->line_start = origin;
    fill_line(ula, 0, ula->vsync ? ZX81_INK : ZX81_PAPER);
}

void zx_ula81_init(ZxUla81 *ula, uint8_t (*pixels)[ZX_PICTURE_WIDTH], const uint8_t *keys,
                   bool nmi_generator)
{
    memset(ula, 0, sizeof *ula);
    ula->pixels = pixels;
    ula->keys = keys;
    ula->pal = true;
    ula->nmi_generator = nmi_generator;
    zx_ula81_reset(ula, 0);
}

void zx_ula81_reset(ZxUla81 *ula, int32_t t)
{
    ula->nmi_on = false;
    ula->vsync = false;
    ula->line = 0;
    ula->next_hsync = t + ZX81_HSYNC_START;
    ula->line_start = t;
    ula->frame_start = t;
    ula->tv_line = 0;
    ula->frame_done = false;
}

bool zx_ula81_advance(ZxUla81 *ula, int32_t t)
{
    bool nmi = false;
    while (ula->next_hsync <= t) {
        int32_t pulse = ula->next_hsync;
        ula->line = ula->vsync ? 0u : (uint8_t)((ula->line + 1u) & 7u);
        nmi = ula->nmi_on;
        ula->next_hsync = pulse + ZX81_LINE_TSTATES;
        new_line(ula, pulse, pulse + HSYNC_LENGTH);
    }
    return nmi;
}

uint8_t zx_ula81_fetch(ZxUla81 *ula, int32_t t, uint16_t address, uint8_t opcode, uint8_t i,
                       const uint8_t *rom)
{
    uint8_t pattern, *row;
    int32_t x;
    unsigned bit;
    if (address < 0x8000u || (opcode & 0x40u)) {
        return opcode;
    }
    /* the ULA reads the ROM (A14 low); the RAM pack does not answer it */
    pattern = i < 0x40u ? rom[((unsigned)(i & 0xFEu) << 8) | ((opcode & 0x3Fu) << 3) | ula->line]
                        : 0xFFu;
    if (opcode & 0x80u) {
        pattern = (uint8_t)~pattern;
    }
    row = row_of(ula, ula->tv_line);
    x = tv_x(ula, t + PATTERN_DELAY) - PICTURE_X;
    if (row != NULL && !ula->vsync) {
        for (bit = 0; bit < 8u; bit++, x++) {
            if (x >= 0 && x < ZX_PICTURE_WIDTH && x < TV_WIDTH - PICTURE_X) {
                row[x] = (pattern & (0x80u >> bit)) ? ZX81_INK : ZX81_PAPER;
            }
        }
    }
    return 0x00;                                             /* a NOP to the CPU */
}

uint8_t zx_ula81_keys(const ZxUla81 *ula, uint16_t port)
{
    uint8_t value = 0xFF, high = (uint8_t)(port >> 8);
    unsigned row;
    for (row = 0; row < 8u; row++) {
        if (!(high & (1u << row))) {
            value &= (uint8_t)~ula->keys[row];
        }
    }
    if (!ula->pal) {
        value &= (uint8_t)~0x40u;
    }
    if (!ula->ear_in) {
        value &= (uint8_t)~0x80u;
    }
    return value;
}

uint8_t zx_ula81_read(ZxUla81 *ula, int32_t t, uint16_t port)
{
    uint8_t value = zx_ula81_keys(ula, port);
    if (!ula->nmi_on && !ula->vsync) {
        ula->vsync = true;
        ula->vsync_start = t;
        ula->line = 0;
        fill_line(ula, tv_x(ula, t), ZX81_INK);
    }
    return value;
}

void zx_ula81_write(ZxUla81 *ula, int32_t t, uint16_t port)
{
    if (!(port & 1u)) {
        ula->nmi_on = ula->nmi_generator;
    }
    if (!(port & 2u)) {
        ula->nmi_on = false;
    }
    if (ula->vsync) {
        int32_t length = t - ula->vsync_start;
        ula->vsync = false;
        ula->line = 0;
        ula->next_hsync = t + ZX81_HSYNC_START;    /* the HSYNC counter starts again */
        if (length >= ZX81_VSYNC_FRAME && t - ula->frame_start >= ZX81_FRAME_MIN) {
            end_frame(ula, t, t);
        } else {
            new_line(ula, t, t);
        }
    }
}

void zx_ula81_rebase(ZxUla81 *ula, int32_t delta)
{
    ula->next_hsync -= delta;
    ula->line_start -= delta;
    ula->vsync_start -= delta;
    ula->frame_start -= delta;
    ula->frame_end -= delta;
}
