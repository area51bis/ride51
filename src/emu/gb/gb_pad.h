/*
 * emu/gb/gb_pad.h - The Game Boy's pad: P1's matrix (23 §2, D-147).
 *
 * P1's bits 4 and 5 select the directions and the buttons (low: chosen);
 * its bits 0-3 read the chosen lines, low for a key held. A line going
 * low (a key pressed while its row is chosen, or a row chosen with a key
 * held) raises the joypad interrupt.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_GB_GB_PAD_H
#define EMU_GB_GB_PAD_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

/* The keys, as gb_pad_set takes them: the directions' row, then the buttons'. */
#define GB_PAD_RIGHT  0x01u
#define GB_PAD_LEFT   0x02u
#define GB_PAD_UP     0x04u
#define GB_PAD_DOWN   0x08u
#define GB_PAD_A      0x10u
#define GB_PAD_B      0x20u
#define GB_PAD_SELECT 0x40u
#define GB_PAD_START  0x80u

typedef struct GbPad {
    uint8_t select;          /* P1's bits 4-5 as written */
    uint8_t held;            /* GB_PAD_* */
} GbPad;

/* P1 as read. */
uint8_t gb_pad_read(const GbPad *pad);

/* P1 written, the keys held: true if a line went low (the interrupt). */
bool gb_pad_write(GbPad *pad, uint8_t value);
bool gb_pad_set(GbPad *pad, uint8_t held);

CORE_EXTERN_C_END

#endif /* EMU_GB_GB_PAD_H */
