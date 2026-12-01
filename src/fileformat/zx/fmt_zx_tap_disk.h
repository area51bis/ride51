/*
 * fileformat/zx/fmt_zx_tap_disk.h - A tape's program as a disk that boots it,
 * as bytes: a TR-DOS disk for the Pentagon (D-060's Pentagon step 5), a
 * +3DOS disk for the +3 (D-080 step 3).
 *
 * Every file of the tape (a header and its data: BASIC programs and
 * CODE) goes onto a blank disk, in the tape's order. The first program
 * is named as the disk system boots it: "boot" (TR-DOS runs it when it
 * starts), "DISK" (the +3's Loader loads it); the other files keep their
 * tape names (8 characters; +3DOS's in capitals, a character its names
 * cannot have made "_"; a number at the end when two would be the same).
 * A program's loading statements become the disk system's: each LOAD ""
 * (or LOAD "name"), CODE, SCREEN$ or a program, is the file the tape
 * would give it (the next of its kind after the program, by name when it
 * has one) and becomes, with what followed it on the line kept:
 * - TR-DOS: RANDOMIZE USR 15619: REM : LOAD "<its disk name>" CODE ...
 *   (a program: without CODE; SCREEN$: CODE, as it was saved at 16384).
 *   TR-DOS takes the rest of the line as its command, so such a statement
 *   ends its line: what was after it goes on the next lines, numbered on
 *   from the line's (a line that cannot split before the next line's
 *   number is refused). A tape's LOAD leaves the upper screen's channel
 *   (S) open, TR-DOS's another: the line after a TR-DOS load starts with
 *   PRINT ; which opens it again (programs that print with RST 10h at
 *   once need it).
 * - +3DOS: LOAD "<its disk name>" CODE ... in its place (+3 BASIC loads
 *   from the default drive, A: when the Loader booted the disk).
 * A program keeps its variables and its LINE.
 * A tape of CODE alone (an assembler's program) gets a boot program of
 * its own (LINE 10): CLEAR below the first file (when it is above 6000h),
 * a load of each file in order, then RANDOMIZE USR the first's address:
 * the first file is the program, started at its first byte.
 *
 * Refused: headerless blocks (a custom loader's), arrays, DATA, a LOAD
 * whose file is not on the tape after the program, an empty tape, more
 * files or bytes than a disk holds. A loader that loads in a loop, or
 * reaches its loads by GO TO in another order than the tape's, is not
 * followed (the files are matched in the program's order).
 *
 * Thread-safety: pure functions.
 */
#ifndef FILEFORMAT_ZX_FMT_ZX_TAP_DISK_H
#define FILEFORMAT_ZX_FMT_ZX_TAP_DISK_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define FMT_ZX_TRDOS_ENTRY 15619u   /* RANDOMIZE USR 15619: TR-DOS runs the REM's command */

/* The tape `tap` as a TRD (`*trd` allocated with core_alloc). */
CoreStatus fmt_zx_tap_to_trd(const uint8_t *tap, size_t size, uint8_t **trd, size_t *trd_size,
                             CoreError *error);

/* The tape `tap` as a +3DOS disk, a DSK (`*dsk` allocated with core_alloc). */
CoreStatus fmt_zx_tap_to_dsk(const uint8_t *tap, size_t size, uint8_t **dsk, size_t *dsk_size,
                             CoreError *error);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_ZX_FMT_ZX_TAP_DISK_H */
