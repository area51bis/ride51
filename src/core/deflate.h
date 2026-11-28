/*
 * core/deflate.h - DEFLATE compression (RFC 1951) and its zlib wrapping
 * (RFC 1950), our own (D-001): what PNG pictures carry (core/png).
 *
 * LZ77 over a 32 KB window, matches found through hash chains of three
 * bytes (a bounded number of candidates each), coded with the fixed
 * Huffman codes; a block that would come out larger is stored. core_inflate
 * reads what it writes.
 *
 * Ownership: nothing is kept; the output is appended to the caller's
 * buffer. Thread-safety: reentrant.
 */
#ifndef CORE_DEFLATE_H
#define CORE_DEFLATE_H

#include "core/str.h"

CORE_EXTERN_C_BEGIN

/* `in` as one raw DEFLATE stream, appended to `out`. */
void core_deflate(const uint8_t *in, size_t size, CoreStrBuf *out);

/* `in` as a zlib stream (header, DEFLATE, Adler-32), appended to `out`. */
void core_zlib_compress(const uint8_t *in, size_t size, CoreStrBuf *out);

CORE_EXTERN_C_END

#endif /* CORE_DEFLATE_H */
