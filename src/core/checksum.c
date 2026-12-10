/*
 * core/checksum.c - CRC-32, CRC-64 and SHA-256 (see checksum.h).
 */
#include "core/checksum.h"

#include "core/atomic.h"

#include <string.h>

/* ---- CRC tables ------------------------------------------------------------------ */

/* Slicing by 8: TABLE[0] is the classic byte-at-a-time table; TABLE[k][b]
 * is the CRC of byte b followed by k zero bytes, so eight bytes are folded
 * with eight look-ups and no dependency between them. */
static uint32_t CRC32_TABLE[8][256];
static uint64_t CRC64_TABLE[8][256];
static CoreAtomicI32 tables_state; /* 0 not built, 1 being built, 2 ready */

static void build_tables(void)
{
    unsigned i, k;
    for (i = 0; i < 256; i++) {
        uint32_t c32 = i;
        uint64_t c64 = i;
        for (k = 0; k < 8; k++) {
            c32 = (c32 >> 1) ^ (0xEDB88320u & (0u - (c32 & 1u)));
            c64 = (c64 >> 1) ^ (0xC96C5795D7870F42ull & (0ull - (c64 & 1u)));
        }
        CRC32_TABLE[0][i] = c32;
        CRC64_TABLE[0][i] = c64;
    }
    for (k = 1; k < 8; k++) {
        for (i = 0; i < 256; i++) {
            uint32_t c32 = CRC32_TABLE[k - 1][i];
            uint64_t c64 = CRC64_TABLE[k - 1][i];
            CRC32_TABLE[k][i] = (c32 >> 8) ^ CRC32_TABLE[0][c32 & 0xFFu];
            CRC64_TABLE[k][i] = (c64 >> 8) ^ CRC64_TABLE[0][c64 & 0xFFu];
        }
    }
}

static void ensure_tables(void)
{
    if (CORE_LIKELY(core_atomic_load_i32(&tables_state) == 2)) {
        return;
    }
    if (core_atomic_cas_i32(&tables_state, 0, 1)) {
        build_tables();
        core_atomic_store_i32(&tables_state, 2);
        return;
    }
    while (core_atomic_load_i32(&tables_state) != 2) {
        core_cpu_relax();
    }
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

/* ---- CRC-32 and CRC-64 ----------------------------------------------------------- */

uint32_t core_adler32(uint32_t adler, const void *data, size_t size)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t a = adler & 0xFFFFu, b = adler >> 16;
    while (size > 0) {
        size_t n = size < 5552 ? size : 5552;   /* sums that cannot overflow 32 bits */
        size -= n;
        while (n-- > 0) {
            a += *p++;
            b += a;
        }
        a %= 65521u;
        b %= 65521u;
    }
    return b << 16 | a;
}

uint32_t core_crc32(uint32_t crc, const void *data, size_t size)
{
    const uint8_t *p = (const uint8_t *)data;
    uint32_t c = ~crc;
    ensure_tables();
    for (; size >= 8; size -= 8, p += 8) {
        uint32_t lo = c ^ le32(p);
        uint32_t hi = le32(p + 4);
        c = CRC32_TABLE[7][lo & 0xFFu] ^ CRC32_TABLE[6][(lo >> 8) & 0xFFu] ^
            CRC32_TABLE[5][(lo >> 16) & 0xFFu] ^ CRC32_TABLE[4][lo >> 24] ^
            CRC32_TABLE[3][hi & 0xFFu] ^ CRC32_TABLE[2][(hi >> 8) & 0xFFu] ^
            CRC32_TABLE[1][(hi >> 16) & 0xFFu] ^ CRC32_TABLE[0][hi >> 24];
    }
    for (; size > 0; size--) {
        c = CRC32_TABLE[0][(c ^ *p++) & 0xFFu] ^ (c >> 8);
    }
    return ~c;
}

uint64_t core_crc64(uint64_t crc, const void *data, size_t size)
{
    const uint8_t *p = (const uint8_t *)data;
    uint64_t c = ~crc;
    ensure_tables();
    for (; size >= 8; size -= 8, p += 8) {
        uint32_t lo = (uint32_t)c ^ le32(p);
        uint32_t hi = (uint32_t)(c >> 32) ^ le32(p + 4);
        c = CRC64_TABLE[7][lo & 0xFFu] ^ CRC64_TABLE[6][(lo >> 8) & 0xFFu] ^
            CRC64_TABLE[5][(lo >> 16) & 0xFFu] ^ CRC64_TABLE[4][lo >> 24] ^
            CRC64_TABLE[3][hi & 0xFFu] ^ CRC64_TABLE[2][(hi >> 8) & 0xFFu] ^
            CRC64_TABLE[1][(hi >> 16) & 0xFFu] ^ CRC64_TABLE[0][hi >> 24];
    }
    for (; size > 0; size--) {
        c = CRC64_TABLE[0][(c ^ *p++) & 0xFFu] ^ (c >> 8);
    }
    return ~c;
}

/* ---- SHA-256 ----------------------------------------------------------------------- */

static const uint32_t K[64] = {
    0x428A2F98u, 0x71374491u, 0xB5C0FBCFu, 0xE9B5DBA5u, 0x3956C25Bu, 0x59F111F1u, 0x923F82A4u,
    0xAB1C5ED5u, 0xD807AA98u, 0x12835B01u, 0x243185BEu, 0x550C7DC3u, 0x72BE5D74u, 0x80DEB1FEu,
    0x9BDC06A7u, 0xC19BF174u, 0xE49B69C1u, 0xEFBE4786u, 0x0FC19DC6u, 0x240CA1CCu, 0x2DE92C6Fu,
    0x4A7484AAu, 0x5CB0A9DCu, 0x76F988DAu, 0x983E5152u, 0xA831C66Du, 0xB00327C8u, 0xBF597FC7u,
    0xC6E00BF3u, 0xD5A79147u, 0x06CA6351u, 0x14292967u, 0x27B70A85u, 0x2E1B2138u, 0x4D2C6DFCu,
    0x53380D13u, 0x650A7354u, 0x766A0ABBu, 0x81C2C92Eu, 0x92722C85u, 0xA2BFE8A1u, 0xA81A664Bu,
    0xC24B8B70u, 0xC76C51A3u, 0xD192E819u, 0xD6990624u, 0xF40E3585u, 0x106AA070u, 0x19A4C116u,
    0x1E376C08u, 0x2748774Cu, 0x34B0BCB5u, 0x391C0CB3u, 0x4ED8AA4Au, 0x5B9CCA4Fu, 0x682E6FF3u,
    0x748F82EEu, 0x78A5636Fu, 0x84C87814u, 0x8CC70208u, 0x90BEFFFAu, 0xA4506CEBu, 0xBEF9A3F7u,
    0xC67178F2u,
};

#define ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

static void compress(uint32_t *state, const uint8_t *block)
{
    uint32_t w[64];
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
    uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
    unsigned i;
    for (i = 0; i < 16; i++) {
        w[i] = be32(block + 4 * i);
    }
    for (i = 16; i < 64; i++) {
        uint32_t s0 = ROR(w[i - 15], 7) ^ ROR(w[i - 15], 18) ^ (w[i - 15] >> 3);
        uint32_t s1 = ROR(w[i - 2], 17) ^ ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    for (i = 0; i < 64; i++) {
        uint32_t t1 = h + (ROR(e, 6) ^ ROR(e, 11) ^ ROR(e, 25)) + ((e & f) ^ (~e & g)) + K[i] +
                      w[i];
        uint32_t t2 = (ROR(a, 2) ^ ROR(a, 13) ^ ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g;
        g = f;
        f = e;
        e = d + t1;
        d = c;
        c = b;
        b = a;
        a = t1 + t2;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
    state[5] += f;
    state[6] += g;
    state[7] += h;
}

/* ---- The Merkle-Damgard frame SHA-1 and SHA-256 share ---------------------------- */

typedef void (*CompressFn)(uint32_t *state, const uint8_t *block);

/* `size` more bytes into a digest's 64-byte blocks. */
static void md_update(uint32_t *state, uint64_t *length, uint8_t block[64], size_t *used,
                      CompressFn compress_block, const void *data, size_t size)
{
    const uint8_t *p = (const uint8_t *)data;
    *length += size;
    if (*used > 0) {
        size_t take = 64 - *used < size ? 64 - *used : size;
        memcpy(block + *used, p, take);
        *used += take;
        p += take;
        size -= take;
        if (*used < 64) {
            return;
        }
        compress_block(state, block);
        *used = 0;
    }
    for (; size >= 64; size -= 64, p += 64) {
        compress_block(state, p);
    }
    memcpy(block, p, size);
    *used = size;
}

/* The padding (80h, zeros, the length in bits, big-endian) and the state's `words` as the
 * digest, big-endian. */
static void md_final(uint32_t *state, uint64_t length, uint8_t block[64], size_t used,
                     CompressFn compress_block, unsigned words, uint8_t *digest)
{
    uint64_t bits = length * 8u;
    unsigned i;
    block[used++] = 0x80;
    if (used > 56) {
        memset(block + used, 0, 64 - used);
        compress_block(state, block);
        used = 0;
    }
    memset(block + used, 0, 56 - used);
    for (i = 0; i < 8; i++) {
        block[56 + i] = (uint8_t)(bits >> (56 - 8 * i));
    }
    compress_block(state, block);
    for (i = 0; i < words; i++) {
        digest[4 * i] = (uint8_t)(state[i] >> 24);
        digest[4 * i + 1] = (uint8_t)(state[i] >> 16);
        digest[4 * i + 2] = (uint8_t)(state[i] >> 8);
        digest[4 * i + 3] = (uint8_t)state[i];
    }
}

static void hex(const uint8_t *digest, size_t size, char *out)
{
    static const char DIGITS[] = "0123456789abcdef";
    size_t i;
    for (i = 0; i < size; i++) {
        out[2 * i] = DIGITS[digest[i] >> 4];
        out[2 * i + 1] = DIGITS[digest[i] & 15u];
    }
    out[2 * size] = 0;
}

void core_sha256_init(CoreSha256 *sha)
{
    static const uint32_t INITIAL[8] = {
        0x6A09E667u, 0xBB67AE85u, 0x3C6EF372u, 0xA54FF53Au,
        0x510E527Fu, 0x9B05688Cu, 0x1F83D9ABu, 0x5BE0CD19u,
    };
    memcpy(sha->state, INITIAL, sizeof INITIAL);
    sha->length = 0;
    sha->used = 0;
}

void core_sha256_update(CoreSha256 *sha, const void *data, size_t size)
{
    md_update(sha->state, &sha->length, sha->block, &sha->used, compress, data, size);
}

void core_sha256_final(CoreSha256 *sha, uint8_t digest[CORE_SHA256_SIZE])
{
    md_final(sha->state, sha->length, sha->block, sha->used, compress, 8, digest);
}

void core_sha256_hex(const uint8_t digest[CORE_SHA256_SIZE], char out[2 * CORE_SHA256_SIZE + 1])
{
    hex(digest, CORE_SHA256_SIZE, out);
}

/* ---- SHA-1 (FIPS 180-4 §6.1) ------------------------------------------------------- */

#define ROL(x, n) (((x) << (n)) | ((x) >> (32 - (n))))

static void sha1_compress(uint32_t *state, const uint8_t *block)
{
    static const uint32_t K1[4] = { 0x5A827999u, 0x6ED9EBA1u, 0x8F1BBCDCu, 0xCA62C1D6u };
    uint32_t w[80];
    uint32_t a = state[0], b = state[1], c = state[2], d = state[3], e = state[4];
    unsigned i;
    for (i = 0; i < 16; i++) {
        w[i] = be32(block + 4 * i);
    }
    for (i = 16; i < 80; i++) {
        w[i] = ROL(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }
    for (i = 0; i < 80; i++) {
        uint32_t f = i < 20 ? (b & c) | (~b & d)
                     : i < 40 || i >= 60 ? b ^ c ^ d
                                         : (b & c) | (b & d) | (c & d);
        uint32_t t = ROL(a, 5) + f + e + K1[i / 20] + w[i];
        e = d;
        d = c;
        c = ROL(b, 30);
        b = a;
        a = t;
    }
    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

void core_sha1_init(CoreSha1 *sha)
{
    static const uint32_t INITIAL[5] = {
        0x67452301u, 0xEFCDAB89u, 0x98BADCFEu, 0x10325476u, 0xC3D2E1F0u,
    };
    memcpy(sha->state, INITIAL, sizeof INITIAL);
    sha->length = 0;
    sha->used = 0;
}

void core_sha1_update(CoreSha1 *sha, const void *data, size_t size)
{
    md_update(sha->state, &sha->length, sha->block, &sha->used, sha1_compress, data, size);
}

void core_sha1_final(CoreSha1 *sha, uint8_t digest[CORE_SHA1_SIZE])
{
    md_final(sha->state, sha->length, sha->block, sha->used, sha1_compress, 5, digest);
}

void core_sha1_hex(const void *data, size_t size, char out[2 * CORE_SHA1_SIZE + 1])
{
    CoreSha1 sha;
    uint8_t digest[CORE_SHA1_SIZE];
    core_sha1_init(&sha);
    core_sha1_update(&sha, data, size);
    core_sha1_final(&sha, digest);
    hex(digest, CORE_SHA1_SIZE, out);
}

bool core_sha1_listed(const char *list, const char *sha1)
{
    const size_t n = 2 * CORE_SHA1_SIZE;
    const char *at = list;
    for (;;) {
        if (strncmp(at, sha1, n) == 0 && (at[n] == ' ' || at[n] == '\0')) {
            return true;
        }
        at = strchr(at, ' ');
        if (at == NULL) {
            return false;
        }
        at++;
    }
}
