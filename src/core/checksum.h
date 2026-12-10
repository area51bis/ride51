/*
 * core/checksum.h - Checksums and digests, our own (D-001): CRC-32 (ZIP,
 * PNG, gzip, xz), CRC-64 (xz), Adler-32 (zlib streams), SHA-256 (FIPS 180-4; the digests of
 * downloaded tools, xz) and SHA-1 (the ROM digests other emulators list).
 *
 * The CRCs read eight bytes at a time through tables built on first use
 * (slicing by 8); SHA-256 and SHA-1 are the plain compression functions, a block of
 * 64 bytes at a time.
 *
 * Ownership: nothing is kept; a CoreSha256 or CoreSha1 is the caller's. Thread-safety:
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

#define CORE_SHA1_SIZE 20

typedef struct CoreSha1 {
    uint32_t state[5];
    uint64_t length;            /* bytes so far */
    uint8_t  block[64];
    size_t   used;              /* bytes of `block` waiting */
} CoreSha1;

void core_sha1_init(CoreSha1 *sha);
void core_sha1_update(CoreSha1 *sha, const void *data, size_t size);
void core_sha1_final(CoreSha1 *sha, uint8_t digest[CORE_SHA1_SIZE]);

/* The SHA-1 of `size` bytes as 40 lowercase hexadecimal digits and a 0. */
void core_sha1_hex(const void *data, size_t size, char out[2 * CORE_SHA1_SIZE + 1]);

/* Whether `sha1` (40 lowercase digits) is one of `list`'s SHA-1s (lowercase, a space apart). */
bool core_sha1_listed(const char *list, const char *sha1);

CORE_EXTERN_C_END

#endif /* CORE_CHECKSUM_H */
