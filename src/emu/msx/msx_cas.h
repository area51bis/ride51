/*
 * emu/msx/msx_cas.h - The MSX's tapes: CAS files, and the files a tape
 * holds (16 §6).
 *
 * A CAS file is a tape's blocks without their sound (fileformat/msx's
 * fmt_msx_cas: each block from its mark, up to the next one). It is
 * played as a TZX of Kansas City Standard blocks (4Bh; the tape
 * player's): 1200 baud, a 0 one cycle at 1200 Hz, a 1 two at 2400 Hz,
 * each byte a start bit (0), eight bits from the lowest, two stop bits
 * (1); each block after a header tone at 2400 Hz, long (16000 pulses)
 * before a file's header, short (4000) before its data, then a second of
 * silence.
 *
 * A file on tape: a header block, ten bytes of its kind (D3h a BASIC
 * program CSAVEd, EAh a text SAVEd, D0h a binary BSAVEd) and six of its
 * name; then its data blocks (a binary's: its first and last addresses
 * and its entry, then the bytes from the first to the last).
 *
 * Ownership: what is made is core_alloc'd for the caller. Thread-safety:
 * reentrant.
 */
#ifndef EMU_MSX_MSX_CAS_H
#define EMU_MSX_MSX_CAS_H

#include "core/status.h"
#include "fileformat/msx/fmt_msx_cas.h"

CORE_EXTERN_C_BEGIN

/* A file's kind, by its header block's first ten bytes. */
typedef enum MsxTapeFile {
    MSX_TAPE_NONE,          /* not a file's header */
    MSX_TAPE_BASIC,         /* D3h: CLOAD */
    MSX_TAPE_ASCII,         /* EAh: LOAD"CAS:" */
    MSX_TAPE_BINARY         /* D0h: BLOAD"CAS:" */
} MsxTapeFile;

/* Whether `data` is a CAS file (it starts with a block's header). */
bool msx_cas_is(const uint8_t *data, size_t size);

/* The CAS file as a TZX of 4Bh blocks, core_alloc'd into `*tzx`. Fails on a file with no
 * block. */
CoreStatus msx_cas_to_tzx(const uint8_t *data, size_t size, uint8_t **tzx, size_t *tzx_size,
                          CoreError *error);

/* A block's file kind, and its name (FMT_MSX_CAS_NAME characters and a 0) if `name`. */
MsxTapeFile msx_tape_file(const uint8_t *block, size_t length, char *name);

CORE_EXTERN_C_END

#endif /* EMU_MSX_MSX_CAS_H */
