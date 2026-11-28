/*
 * emu/zx/zx_text.h - The screen read back as text (headless output, tests).
 *
 * Each 8x8 cell of the bitmap is matched against the character set the
 * system variable CHARS points to (the ROM's at 3D00h unless a program
 * changed it), as it is or inverted (INVERSE, the cursor); attributes are
 * ignored. Cells that match no character read as '?'; a blank cell is a
 * space. 127 is the ROM's copyright sign.
 */
#ifndef EMU_ZX_ZX_TEXT_H
#define EMU_ZX_ZX_TEXT_H

#include "emu/zx/zx_machine.h"

CORE_EXTERN_C_BEGIN

#define ZX_TEXT_COLUMNS 32u
#define ZX_TEXT_ROWS    24u

/* Row `row` (0-23): 32 characters and a terminating zero. */
void zx_text_row(const ZxMachine *machine, unsigned row, char out[ZX_TEXT_COLUMNS + 1]);

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_TEXT_H */
