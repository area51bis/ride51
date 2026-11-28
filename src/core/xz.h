/*
 * core/xz.h - Decompression of .xz files (the xz file format 1.1 and its
 * LZMA2 filter), our own (D-001): toolchains come as .tar.xz (D-054).
 *
 * A stream decoder: input and output go through in pieces of any size,
 * so a 500 MB archive never needs to be in memory. What it checks: the
 * stream header and footer, every block header's CRC-32, the block's
 * sizes, its check (CRC-32, CRC-64 or SHA-256) and the index against the
 * blocks seen. Streams may follow one another, with stream padding
 * between them.
 *
 * Limits: LZMA2 is the only filter (BCJ and delta, which `xz` adds only
 * when asked, fail with CORE_STATUS_UNSUPPORTED, as do check types other
 * than none, CRC-32, CRC-64 and SHA-256). The dictionary is allocated as
 * large as the block's header says, up to the limit given at creation.
 *
 * Ownership: CoreXz owns its dictionary. Thread-safety: one decoder per
 * thread; separate decoders are independent.
 */
#ifndef CORE_XZ_H
#define CORE_XZ_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

typedef struct CoreXz CoreXz;

/* True if `data` starts with the magic bytes of an xz stream. */
bool core_xz_is_xz(const uint8_t *data, size_t size);

/* A decoder that refuses dictionaries larger than `dict_max` bytes
 * (CORE_STATUS_LIMIT_EXCEEDED); `xz -9` uses 64 MB. */
CoreXz *core_xz_create(size_t dict_max);
void core_xz_destroy(CoreXz *xz);

/* Decodes from `in` into `out`: *in_used bytes of the input are taken and
 * *out_written bytes made. It stops when the input is all taken or the
 * output is full, so it is called again with the rest of the input or
 * more room. After an error every call fails again. */
CoreStatus core_xz_decode(CoreXz *xz, const uint8_t *in, size_t in_size, size_t *in_used,
                          uint8_t *out, size_t out_size, size_t *out_written, CoreError *err);

/* At the end of the input: OK if it ended after a whole stream (and its
 * padding), CORE_STATUS_PARSE_ERROR if it was cut short. */
CoreStatus core_xz_finish(CoreXz *xz, CoreError *err);

CORE_EXTERN_C_END

#endif /* CORE_XZ_H */
