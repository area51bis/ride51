/*
 * emu/gb/gb_pad.c - The pad (see gb_pad.h).
 */
#include "emu/gb/gb_pad.h"

#define SELECT_DIRECTIONS 0x10u
#define SELECT_BUTTONS    0x20u

/* The lines pulled low (bits 0-3 set for each). */
static unsigned low_lines(const GbPad *p)
{
    unsigned lines = 0;
    if (!(p->select & SELECT_DIRECTIONS)) {
        lines |= p->held & 0x0Fu;
    }
    if (!(p->select & SELECT_BUTTONS)) {
        lines |= p->held >> 4;
    }
    return lines;
}

uint8_t gb_pad_read(const GbPad *p)
{
    return (uint8_t)(0xC0u | p->select | (~low_lines(p) & 0x0Fu));
}

bool gb_pad_write(GbPad *p, uint8_t value)
{
    unsigned before = low_lines(p);
    p->select = (uint8_t)(value & (SELECT_DIRECTIONS | SELECT_BUTTONS));
    return (low_lines(p) & ~before) != 0;
}

bool gb_pad_set(GbPad *p, uint8_t held)
{
    unsigned before = low_lines(p);
    p->held = held;
    return (low_lines(p) & ~before) != 0;
}
