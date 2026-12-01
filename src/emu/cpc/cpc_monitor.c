/*
 * emu/cpc/cpc_monitor.c - The monitor (see cpc_monitor.h).
 */
#include "emu/cpc/cpc_monitor.h"

#include "emu/cpc/cpc_ga.h"

#include <string.h>

#define PIXELS_US 16

void cpc_monitor_reset(CpcMonitor *m)
{
    memset(m->pictures, CPC_COLOUR_BLACK, sizeof m->pictures);
    m->drawing = 0;
    m->x = 0;
    m->y = 0;
    m->hsync_start = 0;
    m->hsync_residual = 0;
    m->late = m->interlaced = false;
    m->hsync = m->vsync = false;
    m->fields = 0;
}

/* A line's row in the picture for this field (`y` from the picture's top). */
static unsigned row_of(const CpcMonitor *m, unsigned y)
{
    return 2u * y + (m->late ? 0u : 1u);
}

/* The field just drawn complete: a field not interlaced fills the other row of each line. */
static void field_done(CpcMonitor *m)
{
    unsigned y;
    if (m->interlaced) {
        return;
    }
    for (y = 0; y < CPC_PICTURE_LINES; y++) {
        unsigned row = row_of(m, y);
        memcpy(m->pictures[m->drawing][row ^ 1u], m->pictures[m->drawing][row],
               CPC_PICTURE_WIDTH);
    }
}

static void new_field(CpcMonitor *m, bool late)
{
    unsigned y;
    field_done(m);
    m->drawing ^= 1u;
    m->fields++;
    m->y = 0;
    m->interlaced = late != m->late;
    m->late = late;
    if (!m->interlaced) {
        memset(m->pictures[m->drawing], CPC_COLOUR_BLACK, sizeof m->pictures[0]);
        return;
    }
    /* the last field stays on its rows; this one's start black */
    memcpy(m->pictures[m->drawing], cpc_monitor_picture(m), sizeof m->pictures[0]);
    for (y = 0; y < CPC_PICTURE_LINES; y++) {
        memset(m->pictures[m->drawing][row_of(m, y)], CPC_COLOUR_BLACK, CPC_PICTURE_WIDTH);
    }
}

static void new_line(CpcMonitor *m)
{
    m->x -= CPC_MONITOR_LINE;
    if (++m->y >= CPC_MONITOR_FREE_FIELD) {
        new_field(m, false);
    }
}

/* A C-HSYNC ended: the line's phase set halfway between this pulse's middle and the last
 * one's (where the beam is, from it), as the monitor's phase loop does (the CRTC
 * Compendium, 14.4 and 15.7): a pulse moved for good brings the picture there in two lines;
 * pulses switched between two places every line keep it between them. */
static void hsync_ended(CpcMonitor *m)
{
    int32_t width = m->x - m->hsync_start, error, correction;
    if (width < 0) {
        width += CPC_MONITOR_LINE;
    }
    error = m->x - width / 2;        /* the beam ahead of the middle, in (-1/2, 1/2] line */
    if (error > CPC_MONITOR_LINE / 2) {
        error -= CPC_MONITOR_LINE;
    } else if (error <= -CPC_MONITOR_LINE / 2) {
        error += CPC_MONITOR_LINE;
    }
    correction = (error + m->hsync_residual) / 2;
    m->hsync_residual = error - correction;   /* where this pulse wants the line, from now */
    m->x -= correction;
    if (m->x >= CPC_MONITOR_LINE) {   /* ahead: the line ends now (behind: x < 0, longer) */
        new_line(m);
    }
}

void cpc_monitor_output(CpcMonitor *m, const uint8_t pixels[16], bool hsync, bool vsync)
{
    unsigned i, y;
    if (vsync && !m->vsync) {
        new_field(m, m->x >= CPC_MONITOR_LINE / 2);
    }
    if (hsync && !m->hsync) {
        m->hsync_start = m->x;
    }
    y = m->y - CPC_MONITOR_TOP;
    for (i = 0; i < PIXELS_US; i++) {
        uint32_t x = (uint32_t)(m->x - CPC_MONITOR_LEFT);
        if (x < CPC_PICTURE_WIDTH && y < CPC_PICTURE_LINES) {
            m->pictures[m->drawing][row_of(m, y)][x] = pixels[i];
        }
        if (++m->x >= CPC_MONITOR_LINE) {
            new_line(m);
            y = m->y - CPC_MONITOR_TOP;
        }
    }
    if (!hsync && m->hsync) {
        hsync_ended(m);
    }
    m->hsync = hsync;
    m->vsync = vsync;
}
