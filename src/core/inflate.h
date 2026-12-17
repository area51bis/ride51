/*
 * core/inflate.h - DEFLATE decompression (RFC 1951), our own (D-001): the
 * raw streams ZIP archives carry (core/zip), and the zlib streams (RFC
 * 1950: a header, DEFLATE, an Adler-32) of SZX snapshots and CSW tapes.
 *
 * And gzip files (RFC 1952: a header, DEFLATE, a CRC-32 and the size).
 *
 * The whole stream is in memory and the output goes to a buffer of the
 * caller, whose size is known beforehand (ZIP says it); a stream that
 * would write more, refers before its start, reads past its end or has
 * broken codes fails, never reading or writing out of bounds.
 *
 * Decoding is table driven: a Huffman code of up to 10 bits is one table
 * look-up, longer ones are finished bit by bit (they are rare).
 *
 * Ownership: nothing is kept. Thread-safety: reentrant.
 */
#ifndef CORE_INFLATE_H
#define CORE_INFLATE_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

/* Decompresses the raw DEFLATE stream `in` into `out` (`capacity`
 * bytes); *out_size receives the bytes written. CORE_STATUS_PARSE_ERROR
 * for a broken stream, CORE_STATUS_LIMIT_EXCEEDED when it does not fit. */
CoreStatus core_inflate(const uint8_t *in, size_t in_size, uint8_t *out, size_t capacity,
                        size_t *out_size, CoreError *err);

/* The same for a zlib stream: its 2-byte header (DEFLATE, no preset
 * dictionary) checked, its DEFLATE data inflated, the Adler-32 of the
 * output checked against its last 4 bytes. CORE_STATUS_PARSE_ERROR for a
 * wrong header or checksum. */
CoreStatus core_zlib_inflate(const uint8_t *in, size_t in_size, uint8_t *out, size_t capacity,
                             size_t *out_size, CoreError *err);

/* A gzip stream's uncompressed size, from its trailer (modulo 2^32); 0
 * if it is too short to be one. */
size_t core_gzip_size(const uint8_t *in, size_t in_size);

/* The same for a gzip stream (one member): its header checked and
 * skipped, its DEFLATE data inflated, the CRC-32 and size of the output
 * checked. CORE_STATUS_PARSE_ERROR for a wrong header or trailer. */
CoreStatus core_gzip_inflate(const uint8_t *in, size_t in_size, uint8_t *out, size_t capacity,
                             size_t *out_size, CoreError *err);

CORE_EXTERN_C_END

#endif /* CORE_INFLATE_H */
