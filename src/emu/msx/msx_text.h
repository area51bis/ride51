/*
 * emu/msx/msx_text.h - The screen's text (16 §9 step 2): what a headless
 * run prints and tests look for.
 *
 * In text mode (40 x 24) and graphics 1 (32 x 24) each name table byte is
 * a character: the BIOSes' fonts follow ASCII from 20h to 7Eh; others are
 * shown as spaces. Graphics 2 and multicolor have no text (no rows).
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_MSX_MSX_TEXT_H
#define EMU_MSX_MSX_TEXT_H

#include "emu/msx/msx_machine.h"

CORE_EXTERN_C_BEGIN

#define MSX_TEXT_MAX_COLUMNS 40u

/* The rows and columns of the screen's text now (0 rows: none). */
unsigned msx_text_rows(const MsxMachine *machine);
unsigned msx_text_columns(const MsxMachine *machine);

/* Row `row` into `line` (MSX_TEXT_MAX_COLUMNS + 1 bytes), NUL-ended. */
void msx_text_row(const MsxMachine *machine, unsigned row, char *line);

CORE_EXTERN_C_END

#endif /* EMU_MSX_MSX_TEXT_H */
