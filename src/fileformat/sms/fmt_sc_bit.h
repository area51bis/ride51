/*
 * fileformat/sms/fmt_sc_bit.h - The SC-3000's tapes as BIT files (D-122,
 * MAME's sc3000_bit).
 *
 * A BIT file is text: each '1' a 1 on the tape (two cycles at 2400 Hz),
 * each '0' a 0 (one cycle at 1200 Hz), each ' ' silence for a 0's time
 * (1/1200 s); anything else is skipped. The SC-3000's BASIC writes bytes
 * as Kansas City Standard does at 1200 baud (a 0 start bit, eight bits
 * from the lowest, two 1 stop bits) after a tone of 1s; the file keeps the
 * bits as they are, so any program's tape is one.
 *
 * Played as a TZX (emu/tape): each run of bits a generalized data block
 * (19h, its two symbols the cycles), each run of spaces its pause.
 *
 * Thread-safety: pure functions.
 */
#ifndef FILEFORMAT_SMS_FMT_SC_BIT_H
#define FILEFORMAT_SMS_FMT_SC_BIT_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define FMT_SC_BIT_HZ 1200u     /* a 0's cycles a second; a space lasts one */

/* The tape of BIT file `data` as a TZX file (core_free it). False with why in `error`: no
 * bit in it. */
CoreStatus fmt_sc_bit_to_tzx(const uint8_t *data, size_t size, uint8_t **tzx,
                             size_t *tzx_size, CoreError *error);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_SMS_FMT_SC_BIT_H */
