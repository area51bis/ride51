/*
 * zxformat/zxformat_tap.h - Writing TAP files, as bytes (06 §1).
 *
 * A TAP file is a list of blocks, each its length (2 bytes, little-endian),
 * a flag byte (00h a header, FFh data), the bytes and a checksum (the XOR of
 * the flag and the bytes). A header's 17 bytes are the ROM's: the type (0 a
 * program, 3 CODE), a name of 10 characters padded with spaces, the data's
 * length and two parameters (CODE: the address and 32768; a program: its
 * LINE and the length of the program).
 *
 * Only writing: the emulator plays TAP files as pulses (emu/zx/zx_tape).
 *
 * Thread-safety: pure functions.
 */
#ifndef ZXFORMAT_ZXFORMAT_TAP_H
#define ZXFORMAT_ZXFORMAT_TAP_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define ZXFORMAT_TAP_FLAG_HEADER 0x00u
#define ZXFORMAT_TAP_FLAG_DATA   0xFFu
#define ZXFORMAT_TAP_PROGRAM     0u
#define ZXFORMAT_TAP_CODE        3u
#define ZXFORMAT_TAP_HEADER_SIZE 21u   /* a header block, as the file has it */

/* A block of `size` bytes with its flag: size + 4 bytes into `out`, which
 * has room for `capacity`. Returns the bytes written, 0 when they do not fit. */
size_t zxformat_tap_block(uint8_t *out, size_t capacity, uint8_t flag, const uint8_t *bytes,
                          size_t size);

/* A header block: ZXFORMAT_TAP_HEADER_SIZE bytes (0 when they do not fit). */
size_t zxformat_tap_header(uint8_t *out, size_t capacity, uint8_t type, const char *name,
                           uint16_t length, uint16_t param1, uint16_t param2);

CORE_EXTERN_C_END

#endif /* ZXFORMAT_ZXFORMAT_TAP_H */
