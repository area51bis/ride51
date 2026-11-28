/*
 * z51/z51_output.c - The program's files: .sna, .bin, .tap.
 */
#include "z51/z51_internal.h"

#include "zxformat/zxformat_sna.h"
#include "zxformat/zxformat_tap.h"

#include <stdio.h>
#include <string.h>

/* where the program starts: org, or past the interrupt's table and jump when they go first */
uint16_t z51_start(const Z51 *r)
{
    int32_t v;
    return r->as && z51_asm_symbol(r->as, "@start", &v) ? (uint16_t)v : r->org;
}
void z51_make_sna(const Z51 *r, uint8_t *out)
{
    if (!r->as) {
        return;
    }
    if (r->machine == 128) {
        z51_asm_make_sna128(r->as, z51_start(r), 0, out);
    } else {
        z51_asm_make_sna48(r->as, z51_start(r), out);
    }
}

/* the parts of the memory the program uses (gaps under 64 bytes joined): of the 64K (bank -1; with
 * banks, only under C000h) or of a bank (addresses from C000h) */
static int regions(const Z51 *r, int bank, uint16_t *lo, uint16_t *hi, int max)
{
    int n = 0;
    int32_t top = bank < 0 ? (r->banks ? 0xBFFF : 0xFFFF) : 0x3FFF;
    for (int32_t a = 0; a <= top; a++) {
        if (bank < 0 ? !z51_asm_used(r->as, (uint16_t)a)
                     : !z51_asm_bank_used(r->as, bank, (uint16_t)a)) {
            continue;
        }
        uint16_t at = (uint16_t)(bank < 0 ? a : 0xC000 + a);
        if (n && at - hi[n - 1] <= 64) {
            hi[n - 1] = at;
        } else if (n < max) {
            lo[n] = hi[n] = at, n++;
        }
    }
    return n;
}

size_t z51_make_bin(const Z51 *r, uint8_t *out, size_t cap, uint16_t *start)
{
    uint16_t lo, hi;
    if (!r->as || r->banks || !z51_asm_range(r->as, &lo, &hi) || (size_t)(hi - lo + 1) > cap) {
        return 0;
    }
    memcpy(out, z51_asm_memory(r->as) + lo, (size_t)(hi - lo + 1));
    if (start) {
        *start = lo;
    }
    return (size_t)(hi - lo + 1);
}

/* BASIC: a keyword token and VAL "n" */
static size_t bas_val(uint8_t *b, size_t k, unsigned v)
{
    b[k++] = 0xB0; /* VAL */
    return k + (size_t)snprintf((char *)b + k, 16, "\"%u\"", v);
}
/* : POKE VAL "23388",VAL "v": OUT VAL "32765",VAL "v" (the 128 ROM's BANKM, then the port) */
static size_t bas_page(uint8_t *b, size_t k, unsigned v)
{
    b[k++] = ':', b[k++] = 0xF4; /* POKE */
    k = bas_val(b, k, 23388);
    b[k++] = ',';
    k = bas_val(b, k, v);
    b[k++] = ':', b[k++] = 0xDF; /* OUT */
    k = bas_val(b, k, 32765);
    b[k++] = ',';
    return bas_val(b, k, v);
}

/* 10 CLEAR VAL "n": LOAD ""CODE: ... : RANDOMIZE USR VAL "start" (one LOAD "" CODE for each part of
 * the memory used), then the parts. With banks, each bank's parts after it is paged in (POKE 23388
 * and OUT 32765, as 128K loaders do), and bank 0 back before the start */
size_t z51_make_tap(const Z51 *r, const char *name, uint8_t *out, size_t cap)
{
    if (!r->as) {
        return 0;
    }
    enum { MAXR = 16 };
    uint16_t lo[9][MAXR], hi[9][MAXR]; /* [0]: the 64K; [1 + b]: bank b */
    int n[9] = { 0 };
    n[0] = regions(r, -1, lo[0], hi[0], MAXR);
    for (int b = 0; b < 8 && r->banks; b++) {
        if (b != 2 && b != 5) {
            n[1 + b] = regions(r, b, lo[1 + b], hi[1 + b], MAXR);
        }
    }
    uint16_t clear = r->org;
    for (int i = 0; i < n[0]; i++) {
        if (lo[0][i] >= 0x5E00 && lo[0][i] < clear) {
            clear = lo[0][i];
        }
    }
    uint8_t basic[1024];
    size_t k = 4;
    char num[16];
    basic[k++] = 0xFD; /* CLEAR */
    k = bas_val(basic, k, (unsigned)(clear - 1));
    for (int p = 0; p < 9; p++) {
        if (p && n[p]) {
            k = bas_page(basic, k, 0x10u | (unsigned)(p - 1));
        }
        for (int i = 0; i < n[p]; i++) {
            basic[k++] = ':', basic[k++] = 0xEF, basic[k++] = '"', basic[k++] = '"',
            basic[k++] = 0xAF;
        }
    }
    if (r->banks) {
        k = bas_page(basic, k, 0x10);
    }
    basic[k++] = ':', basic[k++] = 0xF9, basic[k++] = 0xC0,
    basic[k++] = 0xB0; /* RANDOMIZE USR VAL */
    snprintf(num, sizeof num, "\"%u\"", (unsigned)z51_start(r));
    memcpy(basic + k, num, strlen(num)), k += strlen(num);
    basic[k++] = 0x0D;
    basic[0] = 0, basic[1] = 10; /* line 10 */
    basic[2] = (uint8_t)(k - 4), basic[3] = (uint8_t)((k - 4) >> 8);
    size_t at = 0, b;
    if (!(b = zxformat_tap_header(out + at, cap - at, ZXFORMAT_TAP_PROGRAM, name, (uint16_t)k, 10,
                                  (uint16_t)k))) {
        return 0;
    }
    at += b;
    if (!(b = zxformat_tap_block(out + at, cap - at, ZXFORMAT_TAP_FLAG_DATA, basic, k))) {
        return 0;
    }
    at += b;
    for (int p = 0; p < 9; p++) {
        for (int i = 0; i < n[p]; i++) {
            const uint8_t *src = p ? z51_asm_bank(r->as, p - 1) + (lo[p][i] - 0xC000)
                                   : z51_asm_memory(r->as) + lo[p][i];
            uint16_t len = (uint16_t)(hi[p][i] - lo[p][i] + 1);
            if (!(b = zxformat_tap_header(out + at, cap - at, ZXFORMAT_TAP_CODE, name, len,
                                          lo[p][i], 32768))) {
                return 0;
            }
            at += b;
            if (!(b = zxformat_tap_block(out + at, cap - at, ZXFORMAT_TAP_FLAG_DATA, src, len))) {
                return 0;
            }
            at += b;
        }
    }
    return at;
}

size_t z51_sna_size(const Z51 *r)
{
    return r->machine == 128 ? ZXFORMAT_SNA128_SIZE : ZXFORMAT_SNA48_SIZE;
}
