/*
 * emu/cpc/cpc_text.h - The screen read back as text (headless output,
 * tests).
 *
 * The screen as the CRTC lays it out (R12-R13 its start, R1 characters a
 * row, R6 rows, 8 rasters a row), read from the RAM in the mode shown: a
 * text cell is 8 pixels across (4 bytes in modes 0 and 3, 2 in mode 1, 1
 * in mode 2), pen 0 its paper and any other pen its ink. Each cell is
 * matched against the font in the lower ROM (3800h), as it is or
 * inverted (the cursor): the printable ASCII characters, and the
 * copyright sign as its code in the font (A4h); a blank cell is a space,
 * one that matches nothing '?'.
 */
#ifndef EMU_CPC_CPC_TEXT_H
#define EMU_CPC_CPC_TEXT_H

#include "emu/cpc/cpc_machine.h"

CORE_EXTERN_C_BEGIN

#define CPC_TEXT_MAX_COLUMNS 128u
#define CPC_TEXT_COPYRIGHT   0xA4u   /* the font's copyright sign */

/* The rows and columns of text the screen has now. */
unsigned cpc_text_rows(const CpcMachine *machine);
unsigned cpc_text_columns(const CpcMachine *machine);

/* Row `row`: its characters and a terminating zero. */
void cpc_text_row(const CpcMachine *machine, unsigned row, char out[CPC_TEXT_MAX_COLUMNS + 1]);

CORE_EXTERN_C_END

#endif /* EMU_CPC_CPC_TEXT_H */
