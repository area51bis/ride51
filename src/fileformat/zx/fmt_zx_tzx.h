/*
 * fileformat/zx/fmt_zx_tzx.h - A tape as a TZX file, as bytes (the IDE's
 * `zx.output` tzx, D-117).
 *
 * TZX 1.20: the signature "ZXTape!", 1Ah and the version (1, 20), then a
 * block for each of the TAP's: ID 10h, the ROM's standard speed, its pause
 * after (1000 ms; none after the last) and the block's bytes as the TAP
 * has them (flag, data, checksum). Every block a TAP may hold is taken,
 * headerless ones (a custom loader's) too.
 *
 * Refused: a block cut short, an empty tape.
 *
 * Thread-safety: pure functions.
 */
#ifndef FILEFORMAT_ZX_FMT_ZX_TZX_H
#define FILEFORMAT_ZX_FMT_ZX_TZX_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define FMT_ZX_TZX_HEADER_SIZE 10u   /* signature, 1Ah, the version's two bytes */
#define FMT_ZX_TZX_PAUSE_MS    1000u /* after each block but the last */

/* The tape `tap` as a TZX (`*tzx` allocated with core_alloc). */
CoreStatus fmt_zx_tap_to_tzx(const uint8_t *tap, size_t size, uint8_t **tzx, size_t *tzx_size,
                             CoreError *error);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_ZX_FMT_ZX_TZX_H */
