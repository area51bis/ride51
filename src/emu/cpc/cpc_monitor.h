/*
 * emu/cpc/cpc_monitor.h - The CPC's monitor (15 §5, D-083).
 *
 * The picture is where the beam is, in pixels of mode 2's width (1/16
 * µs). The beam runs along a line of 64 µs by itself; each C-HSYNC the
 * Gate Array sends sets it halfway between that pulse's middle and the
 * last one's (the monitor's phase loop): a C-HSYNC shortened by 1 µs for
 * good moves the picture half a character in two lines, as a CTM does
 * (14.4 and 15.7 of Longshot's CRTC Compendium); pulses switched between
 * two places every line (R2 or R3 changed each line: Pinball Dreams'
 * eagle, Shaker's D6) keep it between them. A field
 * starts at each C-VSYNC (or every 330 lines without one).
 *
 * The picture has a row for each half line. A C-VSYNC in the second half
 * of a line (the CRTC's interlace, 19.5) puts its field's lines half a
 * line higher than one at a line's start: fields of both kinds in turn
 * are interlaced, each drawn on its own rows over the other's, which stay
 * (the screen's persistence); a field like the one before fills both rows
 * of each line.
 *
 * What it shows is 48 µs of each line from 10.5 µs after the C-HSYNC's
 * middle (768 pixels) and 272 lines from the 31st after the C-VSYNC, a CTM
 * 644's (the CRTC Compendium, 16.1 and 23.3: 272 lines from the 34th after
 * the CRTC's VSYNC, which the C-VSYNC follows by two HSYNCs): with the
 * firmware's CRTC values, the 40 × 25 characters with 4 characters of
 * border at each side, 39 lines above and 33 below.
 *
 * Two pictures: the one being drawn and the last complete one.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_CPC_CPC_MONITOR_H
#define EMU_CPC_CPC_MONITOR_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define CPC_PICTURE_WIDTH  768
#define CPC_PICTURE_LINES  272
#define CPC_PICTURE_HEIGHT (2 * CPC_PICTURE_LINES)   /* rows: half lines */
#define CPC_MONITOR_LINE   1024   /* pixels: a line of 64 µs */
#define CPC_MONITOR_LEFT   169    /* pixels from the C-HSYNC's middle to the picture */
#define CPC_MONITOR_TOP    31     /* lines from the C-VSYNC to the picture */
#define CPC_MONITOR_FREE_FIELD 330   /* lines: a field without C-VSYNC */

typedef struct CpcMonitor {
    uint8_t  pictures[2][CPC_PICTURE_HEIGHT][CPC_PICTURE_WIDTH];   /* hardware colours */
    unsigned drawing;            /* the picture being drawn; the other the last complete */
    int32_t  x;                  /* the beam in its line, pixels */
    unsigned y;                  /* lines since the field started */
    int32_t  hsync_start;        /* where the beam was when the C-HSYNC started */
    int32_t  hsync_residual;     /* the last C-HSYNC's middle from the line's phase, pixels */
    bool     late;               /* this field's C-VSYNC came in a line's second half */
    bool     interlaced;         /* its C-VSYNC came in the other half than the last one's */
    bool     hsync, vsync;       /* the inputs at the last µs */
    uint64_t fields;             /* pictures completed */
} CpcMonitor;

void cpc_monitor_reset(CpcMonitor *monitor);

/* A µs of the Gate Array's output: its 16 pixels, its C-HSYNC and C-VSYNC. */
void cpc_monitor_output(CpcMonitor *monitor, const uint8_t pixels[16], bool hsync, bool vsync);

/* The last complete picture. */
CORE_INLINE const uint8_t *cpc_monitor_picture(const CpcMonitor *monitor)
{
    return &monitor->pictures[monitor->drawing ^ 1u][0][0];
}

CORE_EXTERN_C_END

#endif /* EMU_CPC_CPC_MONITOR_H */
