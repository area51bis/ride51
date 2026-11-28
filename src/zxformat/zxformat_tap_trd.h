/*
 * zxformat/zxformat_tap_trd.h - A tape's program as a TR-DOS disk the
 * Pentagon boots (D-060's Pentagon step 5), as bytes.
 *
 * Every file of the tape (a header and its data: BASIC programs and
 * CODE) goes onto a blank disk (zxformat_scl.h's layout), in the tape's
 * order. The first program is named "boot", which TR-DOS runs when it
 * starts; the other files keep their tape names (8 characters; a number
 * at the end when two would be the same). A program's loading statements
 * become TR-DOS's: each LOAD "" (or LOAD "name"), CODE, SCREEN$ or a
 * program, is the file the tape would give it (the next of its kind
 * after the program, by name when it has one) and becomes
 *     RANDOMIZE USR 15619: REM : LOAD "<its disk name>" CODE ...
 * (a program: without CODE; SCREEN$: CODE, as it was saved at 16384),
 * what followed it on the line kept. TR-DOS takes the rest of the line
 * as its command, so such a statement ends its line: what was after it
 * goes on the next lines, numbered on from the line's (a line that
 * cannot split before the next line's number is refused). A tape's LOAD
 * leaves the upper screen's channel (S) open, TR-DOS's another: the
 * line after a TR-DOS load starts with PRINT ; which opens it again
 * (programs that print with RST 10h at once need it). A program keeps
 * its variables and its LINE.
 * A tape of CODE alone (an assembler's program) gets a "boot" of its own
 * (LINE 10): CLEAR below the first file (when it is above 6000h), a
 * TR-DOS load of each file in order, then RANDOMIZE USR the first's
 * address: the first file is the program, started at its first byte.
 *
 * Refused: headerless blocks (a custom loader's), arrays, DATA, a LOAD
 * whose file is not on the tape after the program, an empty tape, more
 * files or sectors than a disk holds. A loader that loads
 * in a loop, or reaches its loads by GO TO in another order than the
 * tape's, is not followed (the files are matched in the program's
 * order).
 *
 * Thread-safety: pure functions.
 */
#ifndef ZXFORMAT_ZXFORMAT_TAP_TRD_H
#define ZXFORMAT_ZXFORMAT_TAP_TRD_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define ZXFORMAT_TRDOS_ENTRY 15619u   /* RANDOMIZE USR 15619: TR-DOS runs the REM's command */

/* The tape `tap` as a TRD (`*trd` allocated with core_alloc). */
CoreStatus zxformat_tap_to_trd(const uint8_t *tap, size_t size, uint8_t **trd, size_t *trd_size,
                               CoreError *error);

CORE_EXTERN_C_END

#endif /* ZXFORMAT_ZXFORMAT_TAP_TRD_H */
