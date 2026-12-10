/*
 * emu/tms9918/tms9918_cmd.c - The V9938's command engine (16 §12): R32-R46,
 * its commands in the bitmap modes (HMMC, YMMM, HMMM, HMMV, LMMC, LMCM,
 * LMMM, LMMV, LINE, SRCH, PSET, POINT, STOP) with their logical operations,
 * S2's CE, TR and BD, S7's color, S8-S9's X. One VRAM access a step, in the
 * chip's access slots, the steps apart as openMSX's (VDPCmdEngine,
 * VDPAccessSlots: in memory cycles, the sprites' cycle added); CPU
 * transfers made at once, as openMSX's.
 */
#include "emu/tms9918/tms9918_internal.h"

#define CMD_TR  0x80u           /* S2: ready for a transfer */
#define CMD_BD  0x10u           /* S2: SRCH found its border */
#define CMD_CE  0x01u           /* S2: a command runs */

#define ARG_MXD 0x20u           /* the expansion VRAM (none here) */
#define ARG_MXS 0x10u
#define ARG_DIY 0x08u
#define ARG_DIX 0x04u
#define ARG_EQ  0x02u
#define ARG_MAJ 0x01u

/* Ticks from a step to the next (at least: then the next slot), and from the start to the
 * first. */
#define AFTER_READ   24u
#define AFTER_SOURCE 32u
#define YMMM_STEP    36u
#define HMMV_STEP    46u
#define MOVE_STEP    60u
#define LMMV_STEP    72u
#define LINE_STEP    84u
#define SRCH_STEP    88u
#define YMMM_LINE    104u
#define HMMV_LINE    104u
#define LINE_BOTH    120u
#define MOVE_LINE    128u
#define LMMV_LINE    130u

/* A bitmap mode's geometry: pixels a line, a byte's pixels (a shift), a pixel's address (Y's
 * mask, X's shift, the bank X's bits choose in graphics 6 and 7). openMSX's Graphic4Mode to
 * Graphic7Mode. */
typedef struct CmdMode {
    uint16_t width;
    uint8_t  pixel_shift;
    uint8_t  x_shift;
    uint16_t y_mask;
    uint8_t  bank_mask;
    uint8_t  bank_shift;
} CmdMode;

static const CmdMode CMD_MODES[4] = {
    { 256, 1, 1, 1023, 0, 0 },          /* graphics 4 */
    { 512, 2, 2, 1023, 0, 0 },          /* graphics 5 */
    { 512, 1, 2, 511, 2, 15 },          /* graphics 6 */
    { 256, 0, 1, 511, 1, 16 },          /* graphics 7 */
};

static const CmdMode *cmd_mode(const Tms9918 *t)
{
    return &CMD_MODES[t->bitmap - 1u];
}

static unsigned pixel_bits(const CmdMode *m)
{
    return 8u >> m->pixel_shift;
}

static unsigned color_mask(const CmdMode *m)
{
    return (1u << pixel_bits(m)) - 1u;
}

/* Pixel (x, y)'s byte. */
static uint32_t address_of(const CmdMode *m, unsigned x, unsigned y)
{
    return ((x & m->bank_mask) << m->bank_shift) | (y & m->y_mask) << 7 |
           (x & (m->width - 1u)) >> m->x_shift;
}

/* Where pixel x's bits are in its byte. */
static unsigned shift_of(const CmdMode *m, unsigned x)
{
    return ((~x) & ((1u << m->pixel_shift) - 1u)) * pixel_bits(m);
}

/* Pixel (x, y); the expansion VRAM's (none): FFh. */
static uint8_t point(const Tms9918 *t, const CmdMode *m, unsigned x, unsigned y, bool ext)
{
    if (ext) {
        return 0xFFu;
    }
    return (uint8_t)((t->vram[address_of(m, x, y)] >> shift_of(m, x)) & color_mask(m));
}

/* ---- Logical operations: the byte written from the one read (`src`), the color in its pixel's
 * bits and the mask of the others. The undefined ones write nothing, nor the T ones a color
 * 0. */

typedef unsigned (*LogOp)(unsigned src, unsigned color, unsigned mask);

static unsigned op_imp(unsigned src, unsigned color, unsigned mask)
{
    return (src & mask) | color;
}

static unsigned op_and(unsigned src, unsigned color, unsigned mask)
{
    return src & (color | mask);
}

static unsigned op_or(unsigned src, unsigned color, unsigned mask)
{
    (void)mask;
    return src | color;
}

static unsigned op_xor(unsigned src, unsigned color, unsigned mask)
{
    (void)mask;
    return src ^ color;
}

static unsigned op_not(unsigned src, unsigned color, unsigned mask)
{
    return (src & mask) | ~(color | mask);
}

static const LogOp LOG_OPS[8] = { op_imp, op_and, op_or, op_xor, op_not, NULL, NULL, NULL };

/* Pixel x of byte `at` (read as `src`) set to `color` by the command's logical operation. */
static void pset(Tms9918 *t, const CmdMode *m, unsigned x, uint32_t at, unsigned src,
                 unsigned color)
{
    unsigned op = t->cmd & 0x0Fu, sh = shift_of(m, x);
    LogOp f = LOG_OPS[op & 7u];
    color &= color_mask(m);
    if (f == NULL || ((op & 8u) && color == 0)) {
        return;
    }
    tms_store(t, at, (uint8_t)f(src, color << sh, (~(color_mask(m) << sh)) & 0xFFu));
}

/* ---- Counting ---- */

static unsigned nx_or_all(unsigned n, unsigned all)
{
    return n ? n : all;
}

/* The pixels (bytes: `bytes`) a line of a command from x0 (and x1) takes: NX, at most to the
 * line's end (its start with DIX); one if outside it. openMSX's clipNX. */
static unsigned clip_nx(const Tms9918 *t, unsigned x0, unsigned x1, unsigned n, bool bytes)
{
    const CmdMode *m = cmd_mode(t);
    unsigned shift = bytes ? m->pixel_shift : 0u, width = m->width >> shift;
    x0 >>= shift;
    x1 >>= shift;
    if (x0 >= width || x1 >= width) {
        return 1;
    }
    n = nx_or_all(n >> shift, width);
    return (t->cmd_arg & ARG_DIX) ? CORE_MIN(n, CORE_MIN(x0, x1) + 1u)
                                  : CORE_MIN(n, width - CORE_MAX(x0, x1));
}

/* Its lines: NY (0: 1024), at most to line 0 with DIY. */
static unsigned clip_ny(const Tms9918 *t, unsigned y0, unsigned y1)
{
    unsigned n = nx_or_all(t->cmd_ny, 1024u);
    return (t->cmd_arg & ARG_DIY) ? CORE_MIN(n, CORE_MIN(y0, y1) + 1u) : n;
}

static int step_x(const Tms9918 *t, bool bytes)
{
    int n = bytes ? 1 << cmd_mode(t)->pixel_shift : 1;
    return (t->cmd_arg & ARG_DIX) ? -n : n;
}

static int step_y(const Tms9918 *t)
{
    return (t->cmd_arg & ARG_DIY) ? -1 : 1;
}

/* ---- Running ---- */

static void done(Tms9918 *t)
{
    t->cmd_status &= (uint8_t)~CMD_CE;
    t->cmd = 0;
    t->cmd_at = TMS_CMD_WAITING;
}

/* The next step at the first slot `delta` memory cycles on (0: the first slot from now). */
static void next(Tms9918 *t, unsigned delta)
{
    t->cmd_at = delta == 0 ? tms_next_slot(t, t->cmd_at) : tms_cmd_slot(t, t->cmd_at, delta);
}

#define FROM_SX 1u              /* a block's source X moves (ASX) */
#define FROM_SY 2u              /* its source line moves (SY) */

/* A block's pixel (byte) done: the next one, or the next line (`line` ticks on instead of
 * `delta`), or the end; the source's X and line too, by `from`. */
static void block_next(Tms9918 *t, bool bytes, unsigned from, unsigned delta, unsigned line)
{
    int tx = step_x(t, bytes), ty = step_y(t);
    t->cmd_adx += (uint32_t)tx;
    t->cmd_asx += (from & FROM_SX) ? (uint32_t)tx : 0u;
    if (--t->cmd_anx != 0) {
        next(t, delta);
        return;
    }
    t->cmd_dy += (uint32_t)ty;
    t->cmd_sy += (from & FROM_SY) ? (uint32_t)ty : 0u;
    t->cmd_ny = (t->cmd_ny - 1u) & 1023u;
    t->cmd_adx = t->cmd_dx;
    t->cmd_asx = (from & FROM_SX) ? t->cmd_sx : t->cmd_asx;
    t->cmd_anx = t->cmd_width;
    if (--t->cmd_lines == 0) {
        done(t);
    } else {
        next(t, line);
    }
}

/* The CPU's transfer awaited: the step when it comes (S7 read, R44 written). */
static bool awaiting(Tms9918 *t)
{
    if (t->cmd_transfer) {
        return false;
    }
    t->cmd_at = TMS_CMD_WAITING;
    return true;
}

static void transfer_next(Tms9918 *t, bool bytes, unsigned from)
{
    block_next(t, bytes, from, 0, 0);
    if (t->cmd != 0) {
        t->cmd_at = t->cmd_transfer ? t->cmd_at : TMS_CMD_WAITING;
    }
}

static void step_point(Tms9918 *t)
{
    t->cmd_color = point(t, cmd_mode(t), t->cmd_sx, t->cmd_sy, (t->cmd_arg & ARG_MXS) != 0);
    done(t);
}

static void step_pset(Tms9918 *t)
{
    const CmdMode *m = cmd_mode(t);
    uint32_t at = address_of(m, t->cmd_dx, t->cmd_dy);
    bool ext = (t->cmd_arg & ARG_MXD) != 0;
    if (t->cmd_phase == 0) {
        t->cmd_dst = ext ? 0u : t->vram[at];
        t->cmd_phase = 1;
        next(t, AFTER_READ);
        return;
    }
    if (!ext) {
        pset(t, m, t->cmd_dx, at, t->cmd_dst, t->cmd_color);
    }
    done(t);
}

static void step_srch(Tms9918 *t)
{
    const CmdMode *m = cmd_mode(t);
    unsigned p = point(t, m, t->cmd_asx, t->cmd_sy, (t->cmd_arg & ARG_MXS) != 0);
    if ((p == (t->cmd_color & color_mask(m))) != ((t->cmd_arg & ARG_EQ) != 0)) {
        t->cmd_status |= CMD_BD;
        done(t);
        return;
    }
    t->cmd_asx += (uint32_t)step_x(t, false);
    if (t->cmd_asx & m->width) {               /* off the line: BD left as it was */
        done(t);
        return;
    }
    next(t, SRCH_STEP);
}

/* LINE: the major axis's pixels, ASX the error (openMSX's, confirmed on the chip: the end
 * tested before Y moves along X, after it along Y; above line 0 it stops). */
static void step_line(Tms9918 *t)
{
    const CmdMode *m = cmd_mode(t);
    uint32_t at = address_of(m, t->cmd_adx, t->cmd_dy);
    bool ext = (t->cmd_arg & ARG_MXD) != 0;
    int tx = step_x(t, false), ty = step_y(t);
    unsigned delta = LINE_STEP;
    if (t->cmd_phase == 0) {
        t->cmd_dst = ext ? 0u : t->vram[at];
        t->cmd_phase = 1;
        next(t, AFTER_READ);
        return;
    }
    if (!ext) {
        pset(t, m, t->cmd_adx, at, t->cmd_dst, t->cmd_color);
    }
    t->cmd_phase = 0;
    if (!(t->cmd_arg & ARG_MAJ)) {
        t->cmd_adx += (uint32_t)tx;
        if (t->cmd_anx++ == t->cmd_nx || (t->cmd_adx & m->width)) {
            done(t);
            return;
        }
        if (t->cmd_asx < t->cmd_ny) {
            t->cmd_asx += t->cmd_nx;
            t->cmd_dy += (uint32_t)ty;
            delta = LINE_BOTH;
            if (ty < 0 && (int32_t)t->cmd_dy < 0) {
                done(t);
                return;
            }
        }
        t->cmd_asx = (t->cmd_asx - t->cmd_ny) & 1023u;
    } else {
        t->cmd_dy += (uint32_t)ty;
        if (ty < 0 && (int32_t)t->cmd_dy < 0) {
            done(t);
            return;
        }
        if (t->cmd_asx < t->cmd_ny) {
            t->cmd_asx += t->cmd_nx;
            t->cmd_adx += (uint32_t)tx;
            delta = LINE_BOTH;
        }
        t->cmd_asx = (t->cmd_asx - t->cmd_ny) & 1023u;
        if (t->cmd_anx++ == t->cmd_nx || (t->cmd_adx & m->width)) {
            done(t);
            return;
        }
    }
    next(t, delta);
}

static void step_lmmv(Tms9918 *t)
{
    const CmdMode *m = cmd_mode(t);
    uint32_t at = address_of(m, t->cmd_adx, t->cmd_dy);
    bool ext = (t->cmd_arg & ARG_MXD) != 0;
    if (t->cmd_phase == 0) {
        t->cmd_dst = ext ? 0u : t->vram[at];
        t->cmd_phase = 1;
        next(t, AFTER_READ);
        return;
    }
    if (!ext) {
        pset(t, m, t->cmd_adx, at, t->cmd_dst, t->cmd_color);
    }
    t->cmd_phase = 0;
    block_next(t, false, 0, LMMV_STEP, LMMV_LINE);
}

static void step_lmmm(Tms9918 *t)
{
    const CmdMode *m = cmd_mode(t);
    uint32_t at = address_of(m, t->cmd_adx, t->cmd_dy);
    bool ext = (t->cmd_arg & ARG_MXD) != 0;
    switch (t->cmd_phase) {
    case 0:
        t->cmd_src = point(t, m, t->cmd_asx, t->cmd_sy, (t->cmd_arg & ARG_MXS) != 0);
        t->cmd_phase = 1;
        next(t, AFTER_SOURCE);
        return;
    case 1:
        t->cmd_dst = ext ? 0u : t->vram[at];
        t->cmd_phase = 2;
        next(t, AFTER_READ);
        return;
    default:
        if (!ext) {
            pset(t, m, t->cmd_adx, at, t->cmd_dst, t->cmd_src);
        }
        t->cmd_phase = 0;
        block_next(t, false, FROM_SX | FROM_SY, MOVE_STEP, MOVE_LINE);
    }
}

static void step_lmcm(Tms9918 *t)
{
    if (awaiting(t)) {
        return;
    }
    t->cmd_color = point(t, cmd_mode(t), t->cmd_asx, t->cmd_sy, (t->cmd_arg & ARG_MXS) != 0);
    t->cmd_transfer = false;
    transfer_next(t, false, FROM_SX | FROM_SY);
}

static void step_lmmc(Tms9918 *t)
{
    const CmdMode *m = cmd_mode(t);
    uint32_t at = address_of(m, t->cmd_adx, t->cmd_dy);
    if (awaiting(t)) {
        return;
    }
    if (!(t->cmd_arg & ARG_MXD)) {
        pset(t, m, t->cmd_adx, at, t->vram[at], t->cmd_color);
    }
    t->cmd_transfer = false;
    transfer_next(t, false, 0);
}

static void step_hmmv(Tms9918 *t)
{
    if (!(t->cmd_arg & ARG_MXD)) {
        tms_store(t, address_of(cmd_mode(t), t->cmd_adx, t->cmd_dy), t->cmd_color);
    }
    block_next(t, true, 0, HMMV_STEP, HMMV_LINE);
}

static void step_hmmm(Tms9918 *t)
{
    const CmdMode *m = cmd_mode(t);
    if (t->cmd_phase == 0) {
        t->cmd_src = (t->cmd_arg & ARG_MXS) ? 0xFFu
                                            : t->vram[address_of(m, t->cmd_asx, t->cmd_sy)];
        t->cmd_phase = 1;
        next(t, AFTER_READ);
        return;
    }
    if (!(t->cmd_arg & ARG_MXD)) {
        tms_store(t, address_of(m, t->cmd_adx, t->cmd_dy), t->cmd_src);
    }
    t->cmd_phase = 0;
    block_next(t, true, FROM_SX | FROM_SY, MOVE_STEP, MOVE_LINE);
}

/* YMMM: lines from SY to DY at DX's X to the line's end (or start). */
static void step_ymmm(Tms9918 *t)
{
    const CmdMode *m = cmd_mode(t);
    bool ext = (t->cmd_arg & ARG_MXD) != 0;
    if (t->cmd_phase == 0) {
        t->cmd_src = ext ? 0xFFu : t->vram[address_of(m, t->cmd_adx, t->cmd_sy)];
        t->cmd_phase = 1;
        next(t, AFTER_READ);
        return;
    }
    if (!ext) {
        tms_store(t, address_of(m, t->cmd_adx, t->cmd_dy), t->cmd_src);
    }
    t->cmd_phase = 0;
    block_next(t, true, FROM_SY, YMMM_STEP, YMMM_LINE);
}

static void step_hmmc(Tms9918 *t)
{
    if (awaiting(t)) {
        return;
    }
    if (!(t->cmd_arg & ARG_MXD)) {
        tms_store(t, address_of(cmd_mode(t), t->cmd_adx, t->cmd_dy), t->cmd_color);
    }
    t->cmd_transfer = false;
    transfer_next(t, true, 0);
}

typedef void (*StepFn)(Tms9918 *t);

/* The commands by R46's high nibble: their step, ticks to the first; whether they move bytes,
 * start ASX at SX, wait for the CPU; their block's size (0: none, 1: from DX and DY, 2: from
 * SX, SY, DX and DY). */
typedef struct Command {
    StepFn  step;
    uint8_t start;
    bool    bytes;
    bool    source;
    bool    transfer;
    uint8_t block;
} Command;

static const Command COMMANDS[16] = {
    { NULL, 0, false, false, false, 0 },          { NULL, 0, false, false, false, 0 },
    { NULL, 0, false, false, false, 0 },          { NULL, 0, false, false, false, 0 },
    { step_point, 63, false, false, false, 0 },   { step_pset, 88, false, false, false, 0 },
    { step_srch, 88, false, true, false, 0 },     { step_line, 112, false, false, false, 0 },
    { step_lmmv, 88, false, false, false, 1 },    { step_lmmm, 64, false, true, false, 2 },
    { step_lmcm, 76, false, true, true, 0 },      { step_lmmc, 88, false, false, true, 1 },
    { step_hmmv, 112, true, false, false, 1 },    { step_hmmm, 100, true, true, false, 2 },
    { step_ymmm, 100, true, false, false, 0 },    { step_hmmc, 112, true, false, true, 1 },
};

/* A command started at the chip's time: its counters (openMSX's start*), TR for the transfers
 * (LMCM's first pixel read at once). STOP, or any outside the bitmap modes, ends the one
 * running. */
static void start(Tms9918 *t)
{
    const Command *c = &COMMANDS[t->cmd >> 4];
    unsigned op = t->cmd >> 4;
    if (c->step == NULL || t->bitmap == 0) {
        done(t);
        return;
    }
    t->cmd_status |= CMD_CE;
    t->cmd_phase = 0;
    t->cmd_ny &= 1023u;
    t->cmd_asx = c->source ? t->cmd_sx : t->cmd_asx;
    t->cmd_adx = t->cmd_dx;
    if (c->block != 0) {
        unsigned sx = c->block == 2u ? t->cmd_sx : t->cmd_dx;
        unsigned sy = c->block == 2u ? t->cmd_sy : t->cmd_dy;
        t->cmd_width = clip_nx(t, sx, t->cmd_dx, t->cmd_nx, c->bytes);
        t->cmd_lines = clip_ny(t, sy, t->cmd_dy);
    } else if (op == 0xAu) {                                  /* LMCM: from SX, SY */
        t->cmd_width = clip_nx(t, t->cmd_sx, t->cmd_sx, t->cmd_nx, false);
        t->cmd_lines = clip_ny(t, t->cmd_sy, t->cmd_sy);
        t->cmd_transfer = true;
    } else if (op == 0xEu) {                                  /* YMMM: DX to the line's end */
        t->cmd_width = clip_nx(t, t->cmd_dx, t->cmd_dx, 512u, true);
        t->cmd_lines = clip_ny(t, t->cmd_sy, t->cmd_dy);
    } else if (op == 0x7u) {                                  /* LINE: ASX its error */
        t->cmd_asx = (t->cmd_nx - 1u) >> 1;
    }
    t->cmd_anx = op == 0x7u ? 0u : t->cmd_width;
    if (c->transfer) {
        t->cmd_status |= CMD_TR;
    }
    t->cmd_at = tms_cmd_slot(t, t->drawn, c->start);
}

void tms_cmd_reset(Tms9918 *t)
{
    t->cmd_sx = t->cmd_sy = t->cmd_dx = t->cmd_dy = t->cmd_nx = t->cmd_ny = 0;
    t->cmd_asx = t->cmd_adx = t->cmd_anx = t->cmd_width = t->cmd_lines = 0;
    t->cmd_color = t->cmd_arg = t->cmd = 0;
    t->cmd_status = 0;
    t->cmd_phase = t->cmd_src = t->cmd_dst = 0;
    t->cmd_transfer = false;
    t->cmd_at = TMS_CMD_WAITING;
}

/* A transfer's byte given or taken: the step at once. */
static void wake(Tms9918 *t)
{
    t->cmd_transfer = true;
    if (t->cmd != 0 && t->cmd_at == TMS_CMD_WAITING) {
        t->cmd_at = t->drawn;
    }
}

/* R32 + `index` written (the chip at its time). */
void tms_cmd_register(Tms9918 *t, unsigned index, uint8_t value)
{
    uint32_t *const COORDS[12] = {
        &t->cmd_sx, &t->cmd_sx, &t->cmd_sy, &t->cmd_sy, &t->cmd_dx, &t->cmd_dx,
        &t->cmd_dy, &t->cmd_dy, &t->cmd_nx, &t->cmd_nx, &t->cmd_ny, &t->cmd_ny,
    };
    static const uint16_t HIGH_MASKS[6] = { 0x100, 0x300, 0x100, 0x300, 0x300, 0x300 };
    if (index < 12u) {                         /* the low byte, or the high bits */
        uint32_t *r = COORDS[index];
        unsigned high = HIGH_MASKS[index >> 1];
        *r = (index & 1u) ? (*r & 0xFFu) | (((unsigned)value << 8) & high)
                          : (*r & high) | value;
        return;
    }
    if (index == 12u) {                        /* the color (a transfer's byte) */
        t->cmd_color = value;
        if (t->cmd == 0) {
            t->cmd_status &= (uint8_t)~CMD_TR;
        }
        wake(t);
    } else if (index == 13u) {
        t->cmd_arg = value;
    } else {
        t->cmd = value;
        start(t);
    }
}

void tms_cmd_step(Tms9918 *t)
{
    COMMANDS[t->cmd >> 4].step(t);
}

void tms_cmd_mode_changed(Tms9918 *t)
{
    if (t->cmd != 0 && t->bitmap == 0) {
        done(t);
    }
}

void tms_cmd_steal(Tms9918 *t, uint64_t at)
{
    t->cmd_at = tms_next_slot(t, at + 1u);
}

uint8_t tms_cmd_status(Tms9918 *t, unsigned n)
{
    uint8_t v;
    switch (n) {
    case 2:
        return t->cmd_status;
    case 7:                                    /* LMCM's pixel; the next one asked for */
        v = t->cmd_color;
        if (t->cmd == 0) {
            t->cmd_status &= (uint8_t)~CMD_TR;
        }
        wake(t);
        return v;
    case 8:
        return (uint8_t)t->cmd_asx;
    default:                                   /* 9: BD cleared */
        t->cmd_status &= (uint8_t)~CMD_BD;
        return (uint8_t)((t->cmd_asx >> 8) | 0xFEu);
    }
}
