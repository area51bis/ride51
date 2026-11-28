/*
 * core/checksum.h - Checksums and digests, our own (D-001): CRC-32 (ZIP,
 * PNG, gzip, xz), CRC-64 (xz), Adler-32 (zlib streams) and SHA-256 (FIPS 180-4; the digests of
 * downloaded tools, xz).
 *
 * The CRCs read eight bytes at a time through tables built on first use
 * (slicing by 8); SHA-256 is the plain compression function, a block of
 * 64 bytes at a time.
 *
 * Ownership: nothing is kept; a CoreSha256 is the caller's. Thread-safety:
 * reentrant (the tables are built once, whichever thread comes first).
 */
#ifndef CORE_CHECKSUM_H
#define CORE_CHECKSUM_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

/* The CRC-32 of ZIP (reflected EDB88320h): `crc` of the bytes before (0
 * to start) updated with `size` more. */
uint32_t core_crc32(uint32_t crc, const void *data, size_t size);

/* The CRC-64 of xz (ECMA-182, reflected C96C5795D7870F42h), the same way. */
uint64_t core_crc64(uint64_t crc, const void *data, size_t size);

/* zlib's Adler-32: `adler` of the bytes before (1 to start) updated with
 * `size` more. */
uint32_t core_adler32(uint32_t adler, const void *data, size_t size);

#define CORE_SHA256_SIZE 32

typedef struct CoreSha256 {
    uint32_t state[8];
    uint64_t length;            /* bytes so far */
    uint8_t  block[64];
    size_t   used;              /* bytes of `block` waiting */
} CoreSha256;

void core_sha256_init(CoreSha256 *sha);
void core_sha256_update(CoreSha256 *sha, const void *data, size_t size);
/* The digest; `sha` must be initialized again before it is used again. */
void core_sha256_final(CoreSha256 *sha, uint8_t digest[CORE_SHA256_SIZE]);

/* `digest` as 64 lowercase hexadecimal digits and a 0. */
void core_sha256_hex(const uint8_t digest[CORE_SHA256_SIZE], char out[2 * CORE_SHA256_SIZE + 1]);

CORE_EXTERN_C_END

#endif /* CORE_CHECKSUM_H */
