/*
 * emu/c64/c64_t64.h - T64 files: tape archives of programs (19 §9).
 *
 * A T64 is not a tape's signal but a list of files: a 64-byte header
 * ("C64" first; at 22h its entries, at 24h those used), then 32 bytes an
 * entry (its kind, 1 a file; its start and end; its bytes' offset; its
 * name), then the bytes. Many files say a wrong end (written by old
 * tools): a file's length is what the archive holds of it, up to the
 * next file's bytes or the archive's end.
 */
#ifndef EMU_C64_C64_T64_H
#define EMU_C64_C64_T64_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

/* The archive's first file as a PRG file (its start, then its bytes; core_free). */
CoreStatus c64_t64_program(const uint8_t *data, size_t size, uint8_t **prg, size_t *prg_size,
                           CoreError *error);

CORE_EXTERN_C_END

#endif /* EMU_C64_C64_T64_H */
