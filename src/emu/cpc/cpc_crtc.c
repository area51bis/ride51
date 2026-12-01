/*
 * emu/cpc/cpc_crtc.c - The 6845 CRTC (see cpc_crtc.h).
 *
 * Technical information from Longshot's "Amstrad CPC CRTC Compendium"
 * (Logon System, 1.11, CC BY-NC-ND): the chapters named below.
 */
#include "emu/cpc/cpc_crtc.h"

#include <string.h>

static uint8_t read_type0(const CpcCrtc *c);
static uint8_t read_type1(const CpcCrtc *c);
static uint8_t read_type2(const CpcCrtc *c);
static uint8_t read_asic(const CpcCrtc *c);
static uint8_t status_none(const CpcCrtc *c);
static uint8_t status_type1(const CpcCrtc *c);

/* 14.6, 14.2, 21: HSYNC 0 is none on types 0 and 1, 16 on the others;
 * VSYNC is 16 lines on types 1 and 2 whatever R3 says, R3's high nibble
 * (0: 16) on the others; the reads by type; R8's skew on types 0, 3 and 4
 * (19.2). */
static const CpcCrtcKind KINDS[CPC_CRTC_TYPES] = {
    { "HD6845S / UM6845", 0, 0, read_type0, status_none, true },
    { "UM6845R", 0, 16, read_type1, status_type1, false },
    { "MC6845", 16, 16, read_type2, status_none, false },
    { "AMS40489 (ASIC)", 16, 0, read_asic, read_asic, true },
    { "AMS40226 (pre-ASIC)", 16, 0, read_asic, read_asic, true },
};

/* The bits each register keeps. */
static const uint8_t MASKS[CPC_CRTC_REGISTERS] = {
    0xFF, 0xFF, 0xFF, 0xFF, 0x7F, 0x1F, 0x7F, 0x7F, 0xFF,
    0x1F, 0x7F, 0x1F, 0x3F, 0xFF, 0x3F, 0xFF, 0x3F, 0xFF,
};

#define R(n) (c->regs[(n)])

const CpcCrtcKind *cpc_crtc_kind(unsigned type)
{
    return &KINDS[type % CPC_CRTC_TYPES];
}

void cpc_crtc_init(CpcCrtc *c, unsigned type)
{
    memset(c, 0, sizeof *c);
    c->type = (uint8_t)(type % CPC_CRTC_TYPES);
    c->kind = &KINDS[c->type];
    cpc_crtc_reset(c);
}

void cpc_crtc_reset(CpcCrtc *c)
{
    const CpcCrtcKind *kind = c->kind;
    uint8_t type = c->type;
    memset(c, 0, sizeof *c);
    c->kind = kind;
    c->type = type;
    c->hdisp = c->vdisp = true;
    c->last_managed = true;
}

static bool asic(const CpcCrtc *c)
{
    return c->type >= 3;
}

static unsigned hsync_width(const CpcCrtc *c)
{
    unsigned width = R(3) & 0x0Fu;
    return width != 0 ? width : c->kind->hsync_zero;
}

static unsigned vsync_width(const CpcCrtc *c)
{
    unsigned lines = c->kind->vsync_fixed ? c->kind->vsync_fixed : (unsigned)(R(3) >> 4);
    return lines != 0 ? lines : 16u;
}

/* 19.3: an interlace mode (R8's bit 0); not while R8's skew blanks the display. */
static bool interlace(const CpcCrtc *c)
{
    return (R(8) & 1u) != 0 && !(c->kind->skew && (R(8) & 0x30u) == 0x30u);
}

/* 19.3.2.2: the interlace video mode (R8 = 3). */
static bool ivm(const CpcCrtc *c)
{
    return interlace(c) && (R(8) & 2u) != 0;
}

/* 19.6: an additional line ends the frame (types 0, 2: ParityR6 odd; the
 * others: an even frame). */
static bool extra_line(const CpcCrtc *c)
{
    bool parity = c->type == 0 || c->type == 2 ? c->parity_r6 : !c->frame_odd;
    return interlace(c) && parity;
}

/* 19.6, 11: the adjust's lines, with the additional line. */
static unsigned adjust_lines(const CpcCrtc *c)
{
    return R(5) + (extra_line(c) ? 1u : 0u);
}

/* 19.8: the raster shown (C9.VMA): type 0's C9 shifted with ParityC9 in
 * IVM (as the line started), type 2's C9.IVM with the frame's parity; the
 * others count it so. */
static void update_ra(CpcCrtc *c)
{
    switch (c->type) {
    case 0:
        c->ra = c->ivm_line ? (uint8_t)(((c->vlc << 1) | c->parity_c9) & 0x1Fu) : c->vlc;
        break;
    case 2:
        c->ra = ivm(c) ? (uint8_t)(((c->c9_ivm << 1) | c->frame_odd) & 0x1Fu) : c->vlc;
        break;
    default:
        c->ra = c->vlc;
        break;
    }
}

/* C9 at its character's end (19.8): type 0 compares in IVM C9.VMA (the
 * line's mode) with R9 adjusted to ParityC9 (the mode now); type 1 in IVM
 * C9 + 1 (R9 even) without bit 0; the ASICs "greater or equal". */
static bool c9_end(const CpcCrtc *c)
{
    unsigned r9 = R(9);
    switch (c->type) {
    case 0: {
        unsigned value = c->ivm_line ? c->ra : c->vlc;
        unsigned target = ivm(c) ? r9 + ((r9 ^ c->parity_c9) & 1u) : r9;
        return value == (target & 0x1Fu);
    }
    case 1:
        if (ivm(c)) {
            return ((c->vlc + (~r9 & 1u)) & 0x1Eu) == (r9 & 0x1Eu);
        }
        return c->vlc == r9;
    case 2:
        return c->vlc == r9;
    default:
        return ivm(c) ? c->vlc >= r9 : c->vlc == r9;
    }
}

/* C9 on the next line of a character (types 1, 3, 4 count by 2 in IVM,
 * the ASICs keeping ParityC9 in bit 0). */
static uint8_t c9_step(const CpcCrtc *c)
{
    unsigned next = c->vlc + 1u;
    if (ivm(c) && (c->type == 1 || c->type >= 3)) {
        next = c->vlc + 2u;
        if (c->type >= 3) {
            next |= c->parity_c9;
        }
    }
    return (uint8_t)(next & 0x1Fu);
}

/* C9 on a character's first line (types 1, 3, 4 in IVM: ParityC9). */
static uint8_t c9_first(const CpcCrtc *c)
{
    return (uint8_t)(ivm(c) && c->type != 0 && c->type != 2 ? c->parity_c9 : 0u);
}

/* 19.5: ParityC9 as C4 changes (or a frame starts). */
static void row_parity(CpcCrtc *c, bool frame)
{
    unsigned r9_odd = R(9) & 1u;
    switch (c->type) {
    case 0:
        c->parity_c9 = c->frame_odd ^ (r9_odd & c->vcc & 1u);
        break;
    case 1:                                            /* 19.5.3: switches if R9 is even */
        c->parity_c9 = frame ? c->frame_odd : c->parity_c9 ^ !r9_odd;
        break;
    case 2:
        break;
    default:                                           /* 19.5.5: switches if R9 is odd */
        c->parity_c9 = frame ? c->frame_odd : c->parity_c9 ^ r9_odd;
        break;
    }
}

/* C4 to the next character. */
static void next_row(CpcCrtc *c)
{
    c->vcc = (uint8_t)((c->vcc + 1u) & 0x7Fu);
    c->row_new = true;
    row_parity(c, false);
}

static uint16_t start_address(const CpcCrtc *c)
{
    return (uint16_t)(((R(12) << 8) | R(13)) & 0x3FFFu);
}

static bool last_condition(const CpcCrtc *c)
{
    return c->vcc == R(4) && c9_end(c);
}

/* ---- VSYNC (16) ------------------------------------------------------------------- */

static void vsync_start(CpcCrtc *c, bool pin, bool from_next_line)
{
    c->vsync_on = true;
    c->vsync = pin;
    c->vsync_count = 0;
    c->vsync_counted = from_next_line;
    c->vsync_blocked = true;
}

/* 16.4.3: on type 2, a VSYNC whose condition comes during HSYNC (C0 from
 * R2 to R2 + R3) is a ghost: counted, its pin off. */
static bool ghost(const CpcCrtc *c)
{
    unsigned from = R(2), to = R(2) + hsync_width(c);
    return c->type == 2 && (c->hsync || (c->hcc >= from && c->hcc <= to));
}

/* 19.5.2, 19.5.5: in IVM with R9 odd, an odd frame's VSYNC on an odd C4
 * comes a line later (types 0, 3, 4). */
static bool vsync_delayed(const CpcCrtc *c)
{
    return c->type != 1 && c->type != 2 && ivm(c) && (R(9) & 1u) && c->frame_odd
           && (c->vcc & 1u);
}

/* C4 = R7 at a line's start: a VSYNC (in mid-line on an even interlaced frame). */
static void vsync_at_line_start(CpcCrtc *c)
{
    bool may;
    unsigned delay = vsync_delayed(c) ? 1u : 0u;
    if (c->vcc != R(7)) {
        c->vsync_blocked = false;
        return;
    }
    if (c->row_lines < delay) {
        return;
    }
    if (asic(c)) {                                    /* 16.4.4: no re-entry protection */
        may = (ivm(c) ? c->row_lines == delay : c->vlc == 0) && !c->vsync_on;
    } else {
        may = !c->vsync_on && !c->vsync_blocked;
        if (c->type == 0 && !c->vsync_allowed) {      /* 16.4.1.2: C0 did not reach 2 before */
            c->vsync_blocked = true;
            may = false;
        }
    }
    if (!may) {
        return;
    }
    if (interlace(c) && !c->frame_odd) {              /* 16.5: half a line later */
        c->mid_vsync = true;
        c->vsync_blocked = true;
    } else {
        vsync_start(c, !ghost(c), false);
    }
}

/* R7 written: the equality may have changed (16.3); C4 = R7 in mid-line (16.4). */
static void r7_written(CpcCrtc *c)
{
    if (c->vcc != R(7)) {
        c->vsync_blocked = false;
        return;
    }
    if (asic(c) || c->vsync_on || c->vsync_blocked) {
        return;
    }
    if (c->type == 0) {
        if (c->hcc < 2) {
            c->vsync_blocked = true;                  /* BLOCKED VSYNC */
        } else {
            vsync_start(c, true, true);               /* counted from the next line */
        }
    } else {
        vsync_start(c, !ghost(c), false);             /* counted as from C0 = 0 */
    }
}

/* ---- A frame, a line --------------------------------------------------------------- */

static void new_frame(CpcCrtc *c)
{
    c->vcc = 0;
    c->vtac = 0;
    c->adjusting = false;
    c->last_line = false;
    /* 19.5: types 0 and 2 take ParityR6, the others switch */
    c->frame_odd = c->type == 0 || c->type == 2 ? c->parity_r6 : !c->frame_odd;
    row_parity(c, true);
    c->vlc = c9_first(c);
    c->c9_ivm = 0;
    c->row_new = true;
    c->frames++;
}

/* Into the vertical adjust: C4 one past R4 on types 0-2 (11.1), kept on 3-4. */
static void begin_adjust(CpcCrtc *c)
{
    c->adjusting = true;
    c->last_line = false;
    c->vtac = 0;
    c->vlc = 0;
    if (!asic(c)) {
        next_row(c);
    }
}

/* The adjust's end (11.3): C9 + 1 reaching R5 (types 0, 3, 4: C9; 1, 2: C5). */
static bool adjust_ends(const CpcCrtc *c, unsigned count)
{
    unsigned lines = adjust_lines(c);
    if (asic(c)) {
        return count + 1u >= lines;
    }
    return lines == 0 || ((count + 1u) & 0x1Fu) == lines;
}

/* 10.3.1, 11.2.2, 13.2: type 0. */
static void count_type0(CpcCrtc *c)
{
    if (!c->c9_managed) {
        /* 13.2.4: C0 did not reach 1: C9 frozen; C4 once if armed at the C0 = 0
         * before (C9 = R9 then), into the additional management on the last line */
        if (c->c4_armed) {
            if (c->last_line && !c->adjusting) {
                c->adjusting = true;
                c->vtac = 0;
                c->last_line = false;
            }
            next_row(c);
        }
        return;
    }
    if (c->adjusting) {
        if (adjust_ends(c, c->vlc)) {
            new_frame(c);
        } else {
            c->vlc = (uint8_t)((c->vlc + 1u) & 0x1Fu);    /* not zeroed: compared with R5 */
        }
    } else if (c->last_line) {
        if (adjust_lines(c) > 0 || !c->vsync_allowed) {   /* decided at C0 = 2 (or never reached) */
            begin_adjust(c);
        } else {
            new_frame(c);
        }
    } else if (c9_end(c)) {
        c->vlc = 0;
        next_row(c);
    } else {
        c->vlc = c9_step(c);
    }
}

/* Types 1 and 2 in the adjust (11.2.3): C9 counts to R9, C4 increments
 * whenever it wraps, C5 counts the lines. */
static void count_adjust_c5(CpcCrtc *c)
{
    if (adjust_ends(c, c->vtac)) {
        new_frame(c);
        return;
    }
    c->vtac = (uint8_t)((c->vtac + 1u) & 0x1Fu);
    if (c->vlc == R(9)) {
        c->vlc = 0;
        next_row(c);
    } else {
        c->vlc = (uint8_t)((c->vlc + 1u) & 0x1Fu);
    }
}

/* 10.3.2, 12.3: type 1. */
static void count_type1(CpcCrtc *c)
{
    if (c->adjusting) {
        count_adjust_c5(c);
    } else if (!c9_end(c)) {
        c->vlc = c9_step(c);
    } else if (c->vcc == R(4)) {
        if (adjust_lines(c) > 0) {
            begin_adjust(c);
        } else {
            new_frame(c);
        }
    } else {
        next_row(c);
        c->vlc = c9_first(c);
    }
}

/* 12.4: type 2. */
static void count_type2(CpcCrtc *c)
{
    if (c->adjusting) {
        count_adjust_c5(c);
    } else if (c->last_line) {
        if (adjust_lines(c) > 0) {
            begin_adjust(c);
        } else {
            new_frame(c);
        }
    } else if (c->vlc != R(9)) {
        /* 19.8.3: C9.IVM restarts at C9 = R9 / 2 too */
        c->c9_ivm = c->vlc == R(9) / 2u ? 0u : (uint8_t)((c->c9_ivm + 1u) & 0x1Fu);
        c->vlc = (uint8_t)((c->vlc + 1u) & 0x1Fu);
    } else {
        c->vlc = 0;
        c->c9_ivm = 0;
        next_row(c);
    }
}

/* 10.3.4, 11.2.6: types 3 and 4: "greater or equal", no overflow. */
static void count_asic(CpcCrtc *c)
{
    if (c->adjusting) {
        if (adjust_ends(c, c->vlc)) {
            new_frame(c);
        } else {
            c->vlc = (uint8_t)((c->vlc + 1u) & 0x1Fu);
        }
    } else if (c->vlc < R(9) && !(ivm(c) && c9_end(c))) {
        c->vlc = c9_step(c);
    } else if (c->vcc == R(4)) {
        if (adjust_lines(c) > 0) {
            c->adjusting = true;
            c->vtac = 0;
            c->vlc = 0;                                 /* 19.6.4: C9 0, C4 kept */
        } else {
            new_frame(c);
        }
    } else {
        next_row(c);
        c->vlc = c9_first(c);
    }
}

static void (*const COUNT[CPC_CRTC_TYPES])(CpcCrtc *c) = {
    count_type0, count_type1, count_type2, count_asic, count_asic,
};

/* A character starts (C0 has its new value): what happens on its position. */
static void character(CpcCrtc *c)
{
    if (c->hcc == R(1)) {
        c->hdisp = false;
        if (c->type == 2 && c->last_line) {            /* 17.4.3 */
            c->ma_row = start_address(c);
        } else if (c9_end(c)                            /* 17: the next row's start */
                   || (c->type == 2 && ivm(c) && c->vlc == R(9) / 2u)) {   /* 19.8.3 */
            c->ma_row = c->ma;
        }
    }
    if (c->hcc == R(2) && !c->hsync && hsync_width(c) != 0) {
        c->hsync = true;
        c->hsync_count = 0;
    }
    if (c->type == 0) {                                /* 13.2.1 */
        if (c->hcc == 1) {
            c->c9_managed = true;
            c->last_line = last_condition(c);
        } else if (c->hcc == 2) {
            c->vsync_allowed = true;
        }
    }
    c->line_end = c->hcc == R(0);                      /* C0 = R0 as the character starts */
    if (c->mid_vsync && c->hcc == R(0) / 2u) {         /* 16.5 */
        c->mid_vsync = false;
        vsync_start(c, !ghost(c), false);
    }
}

/* A line starts (C0 = 0, the counters updated). */
static void line_start(CpcCrtc *c)
{
    c->hcc = 0;
    c->hdisp = true;
    if (c->type == 1 ? c->vcc == 0 && !c->adjusting                     /* 17.4.2 */
                     : c->vcc == 0 && c->vlc == 0 && !c->adjusting) {
        if (c->type != 1) {
            c->ma_row = start_address(c);              /* 17.4.1: VMA' first */
        }
        c->ma = c->type == 1 ? start_address(c) : c->ma_row;
    } else {
        c->ma = c->ma_row;
    }
    if (c->row_lines == 0 && c->vcc == R(6) && (c->type == 0 || c->type == 2)) {
        c->parity_r6 = !c->frame_odd;                  /* 19.5.2, 19.5.4 */
    }
    if (c->type == 0 && ivm(c) != c->ivm_line) {       /* 19.8.1: R8 taken at C0 = 0 */
        c->ivm_line = ivm(c);
        if (c->ivm_line) {
            c->parity_c9 = c->frame_odd ^ (R(9) & c->vcc & 1u);
        }
    }
    update_ra(c);
    if (c->vcc == R(6)) {                              /* 18 */
        c->vdisp = false;
    } else if (c->vcc == 0 && c->vlc == 0 && !c->adjusting) {
        c->vdisp = true;
    }
    if (c->type == 0) {
        c->c4_armed = c->c9_managed && c9_end(c);      /* 13.2.4: if C0 then stays at 0 */
        c->c9_managed = false;
        c->last_line = last_condition(c);
    } else if (c->type == 2) {                         /* 12.4.1 */
        c->last_line = last_condition(c) && !c->last_before && R(2) != 0;
        c->last_managed = !(c->vcc == 0 && c->vlc == 0);
    }
    vsync_at_line_start(c);
    if (c->type == 0) {
        c->vsync_allowed = false;
    }
    character(c);
}

void cpc_crtc_step(CpcCrtc *c)
{
    c->hdisp_history = (uint8_t)(c->hdisp_history << 1 | (c->hdisp ? 1u : 0u));
    if (c->hsync) {
        c->hsync_count = (uint8_t)((c->hsync_count + 1u) & 0x0Fu);
        if (c->hsync_count == (hsync_width(c) & 0x0Fu)) {   /* 14.5: 4 bits, may overflow */
            c->hsync = false;
            if (c->type == 2) {                        /* 12.4.1: the HSYNC's last character */
                c->last_before = last_condition(c);
                c->last_managed |= !c->last_before;
            }
        }
    }
    /* C0 = R0 ends the line; also where C0 was R0 as the character started and R0 has been
     * written in it (the old value is compared: Pinball Dreams' lines split by R0 42 then 20
     * in C0 = 42, by 9 then 63 in C0 = 9), but on type 1 by OUTI and the like
     * (cpc_crtc_write_block) or on the frame's last line enlarged (cpc_crtc_write) */
    if (c->hcc == R(0) || c->line_end) {
        if (c->vsync_on && (c->type != 0 || c->c9_managed)) {   /* 16.4.1.2: C3h frozen */
            if (c->vsync_counted) {
                c->vsync_counted = false;
            } else if (++c->vsync_count >= vsync_width(c)) {
                c->vsync_on = false;
                c->vsync = false;
            }
        }
        COUNT[c->type](c);
        if (c->row_new) {
            c->row_lines = 0;
        } else if (c->row_lines < 0xFFu) {
            c->row_lines++;
        }
        c->row_new = false;
        line_start(c);
        return;
    }
    c->hcc++;
    c->ma = (uint16_t)((c->ma + 1u) & 0x3FFFu);
    character(c);
}

bool cpc_crtc_disp(const CpcCrtc *c)
{
    bool h = c->hdisp;
    if (c->kind->skew) {                               /* 19.2 */
        unsigned skew = (R(8) >> 4) & 3u;
        if (skew == 3) {
            return false;
        }
        if (skew != 0) {
            h = (c->hdisp_history >> (skew - 1u)) & 1u;
        }
    }
    /* 18.2.3: type 1's R6 = 0 makes border while it is 0 */
    return h && c->vdisp && !(c->type == 1 && R(6) == 0);
}

/* ---- Registers ------------------------------------------------------------------------ */

void cpc_crtc_select(CpcCrtc *c, uint8_t value)
{
    c->selected = (uint8_t)(value & 0x1Fu);
}

/* R8 written: the parities by type (19.5). */
static void r8_written(CpcCrtc *c, uint8_t old)
{
    bool was_ivm = (old & 3u) == 3u && !(c->kind->skew && (old & 0x30u) == 0x30u);
    bool was_interlace = (old & 1u) != 0;
    unsigned c4 = c->vcc & 1u, r9_even = ~R(9) & 1u;
    if (c->type == 1 && was_ivm != ivm(c)) {           /* 19.5.3 */
        bool parity = ((c->vlc & 1u) ^ (c4 & r9_even)) != 0;
        if (ivm(c)) {
            if (!c->frame_odd) {
                parity = (c4 & r9_even) != 0;
            }
            c->frame_odd = c->frame_odd && (parity ^ ((c4 & r9_even) != 0));
        } else {
            c->frame_odd = parity;
        }
        c->parity_c9 = parity;
        c->vlc = (uint8_t)((c->vlc & ~1u) | (parity ? 1u : 0u));
    } else if (asic(c) && !was_interlace && interlace(c)) {
        c->parity_c9 = (c->vlc & 1u) != 0;            /* 19.5.5 */
    }
    update_ra(c);                                      /* type 2: at once (19.8.3) */
}

void cpc_crtc_write_block(CpcCrtc *c, uint8_t value)
{
    cpc_crtc_write(c, value);
    if (c->selected == 0 && c->type == 1) {
        c->line_end = false;                           /* 13.7.1.1: the new R0 compared */
    }
}

void cpc_crtc_write(CpcCrtc *c, uint8_t value)
{
    unsigned r = c->selected;
    uint8_t old;
    if (r >= CPC_CRTC_REGISTERS) {
        return;
    }
    old = c->regs[r];
    c->regs[r] = (uint8_t)(value & MASKS[r]);
    switch (r) {
    case 0:
        /* 13.7.1.2: on type 1, R0 enlarged where C0 = R0 on the frame's last line (C9 = R9,
         * C4 = R4, no adjust) enlarges it (Shaker D9); elsewhere the old value ended it */
        if (c->type == 1 && c->line_end && c->regs[0] > c->hcc && last_condition(c) &&
            adjust_lines(c) == 0) {
            c->line_end = false;
        }
        break;
    case 6:
        /* 18.2.2-3: on types 0-2 C4 = R6 takes the display off at once, whatever C0, also in
         * the vertical adjust, until the next frame (not on a frame's first line on 0 and 2:
         * their R6 conflict); 3 and 4 look at it as a line starts only (18.2.4) */
        if (c->type <= 2 && c->vcc == R(6) &&
            !(c->type != 1 && c->vcc == 0 && c->vlc == 0)) {
            c->vdisp = false;
        }
        break;
    case 8:
        r8_written(c, old);
        break;
    case 3:
        if (c->type == 1 && c->hsync && (value & 0x0Fu) == 0) {   /* 14.5.2 */
            c->hsync = false;
        }
        break;
    case 4:
    case 9:
        if (c->type == 2 && c->last_managed && !c->hsync && last_condition(c)) {
            c->last_line = true;                       /* 12.4.1 */
        } else if (c->type == 0 && c->hcc < 2) {       /* 12.2 */
            bool last = last_condition(c);
            if (c->hcc == 1 && c->last_line && !last) {
                c->last_line = false;
                c->adjusting = true;                   /* this line the first additional one */
                c->vtac = 0;
            } else {
                c->last_line = last;
            }
        }
        break;
    case 7:
        r7_written(c);
        break;
    default:
        break;
    }
}

/* ---- Reading (21) ------------------------------------------------------------------- */

static uint8_t read_from(const CpcCrtc *c, unsigned first)
{
    unsigned r = c->selected;
    return (uint8_t)(r >= first && r < CPC_CRTC_REGISTERS ? c->regs[r] : 0x00u);
}

static uint8_t read_type0(const CpcCrtc *c)
{
    return read_from(c, 12);
}

static uint8_t read_type1(const CpcCrtc *c)
{
    return c->selected == 31 ? 0xFF : read_from(c, 14);    /* a register 31 not 0 */
}

static uint8_t read_type2(const CpcCrtc *c)
{
    return read_from(c, 14);
}

/* bit n set when `on` (the ASICs' statuses: each bit's value when its event
 * holds, the other one when not) */
#define STATUS_BIT(n, value, on) ((uint8_t)(((on) ? (value) : !(value)) ? 1u << (n) : 0u))

/* 21.3.4.1: the ASICs' R10 */
static uint8_t asic_status1(const CpcCrtc *c)
{
    const uint8_t *r = c->regs;
    unsigned vsync_lines = (r[3] >> 4) != 0 ? (unsigned)(r[3] >> 4) : 16u;
    bool pointer = c->hcc < r[0] ? (c->ma & 0xFFu) == 0xFFu : (c->ma_row & 0xFFu) == 0x00u;
    return (uint8_t)(STATUS_BIT(0, 1, c->hcc == r[0])
                     | STATUS_BIT(1, 0, c->hcc == r[0] / 2u)
                     | STATUS_BIT(2, 0, r[0] >= r[1] && c->hcc + 1u == r[1])
                     | STATUS_BIT(3, 0, c->hcc == r[2])
                     | STATUS_BIT(4, 0, c->hcc == ((r[2] + (r[3] & 0x0Fu)) & 0xFFu))
                     | STATUS_BIT(5, 0, c->vsync_on && c->vsync_count + 1u == vsync_lines)
                     | 0x40u
                     | STATUS_BIT(7, 0, pointer));
}

/* 21.3.4.2: the ASICs' R11 */
static uint8_t asic_status2(const CpcCrtc *c)
{
    const uint8_t *r = c->regs;
    bool row_end = c->vlc == r[9] && c->hcc == r[0];
    return (uint8_t)(STATUS_BIT(0, 0, row_end && c->vcc == r[4])
                     | STATUS_BIT(1, 0, row_end && c->vcc + 1u == r[6])
                     | STATUS_BIT(2, 0, row_end && c->vcc + 1u == r[7])
                     | ((c->frames & 0x10u) ? 0x08u : 0x00u)
                     | 0x10u
                     | STATUS_BIT(5, 0, c->vlc == r[9])
                     | STATUS_BIT(7, 1, row_end || (c->vlc == 0 && c->hcc < r[0])));
}

/* 21.2.3: by the number's 3 low bits */
static uint8_t read_asic(const CpcCrtc *c)
{
    static const uint8_t REGISTER[8] = { 16, 17, 10, 11, 12, 13, 14, 15 };
    unsigned r = REGISTER[c->selected & 7u];
    return r == 10 ? asic_status1(c) : r == 11 ? asic_status2(c) : c->regs[r];
}

static uint8_t status_none(const CpcCrtc *c)
{
    (void)c;
    return 0xFF;
}

/* 21.3.3: bit 5 the BORDER R6 condition (C4 past the displayed rows) */
static uint8_t status_type1(const CpcCrtc *c)
{
    return (uint8_t)(c->vdisp ? 0x00u : 0x20u);
}

uint8_t cpc_crtc_status(const CpcCrtc *c)
{
    return c->kind->status(c);
}

uint8_t cpc_crtc_read(const CpcCrtc *c)
{
    return c->kind->read(c);
}
