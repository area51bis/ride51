/*
 * fileformat/msx/fmt_msx_cas.c - MSX tapes as CAS files (see fmt_msx_cas.h).
 */
#include "fileformat/msx/fmt_msx_cas.h"

#include "core/alloc.h"
#include "core/str.h"

#include <string.h>

const uint8_t fmt_msx_cas_mark[FMT_MSX_CAS_MARK] = { 0x1F, 0xA6, 0xDE, 0xBA,
                                                      0xCC, 0x13, 0x7D, 0x74 };

#define ASCII_BLOCK 256u
#define ASCII_END   0x1Au

/* A block appended at the next multiple of 8 (zeros before it). */
static void block(CoreStrBuf *cas, const uint8_t *bytes, size_t length)
{
    while (cas->len % FMT_MSX_CAS_MARK != 0) {
        core_strbuf_append_char(cas, 0);
    }
    core_strbuf_append(cas, (const char *)fmt_msx_cas_mark, FMT_MSX_CAS_MARK);
    core_strbuf_append(cas, (const char *)bytes, length);
}

/* A file's header block: FMT_MSX_CAS_ID bytes of `type`, the name (spaces after it). */
static void header(CoreStrBuf *cas, uint8_t type, const char *name)
{
    uint8_t h[FMT_MSX_CAS_ID + FMT_MSX_CAS_NAME];
    size_t n = strlen(name);
    memset(h, type, FMT_MSX_CAS_ID);
    memset(h + FMT_MSX_CAS_ID, ' ', FMT_MSX_CAS_NAME);
    memcpy(h + FMT_MSX_CAS_ID, name, n < FMT_MSX_CAS_NAME ? n : FMT_MSX_CAS_NAME);
    block(cas, h, sizeof h);
}

static uint8_t *take(CoreStrBuf *cas, size_t *size)
{
    *size = cas->len;
    return (uint8_t *)core_strbuf_detach(cas);
}

static void put16(uint8_t *at, unsigned value)
{
    at[0] = (uint8_t)value;
    at[1] = (uint8_t)(value >> 8);
}

uint8_t *fmt_msx_cas_binary(const char *name, uint16_t first, uint16_t entry,
                            const uint8_t *code, size_t length, size_t *size)
{
    CoreStrBuf cas;
    uint8_t *data = (uint8_t *)core_alloc(6 + length);
    core_strbuf_init(&cas);
    header(&cas, FMT_MSX_CAS_BINARY, name);
    put16(data, first);
    put16(data + 2, first + (unsigned)length - 1u);
    put16(data + 4, entry);
    memcpy(data + 6, code, length);
    block(&cas, data, 6 + length);
    core_free(data);
    return take(&cas, size);
}

uint8_t *fmt_msx_cas_ascii(const char *name, const char *text, size_t *size)
{
    CoreStrBuf cas;
    size_t length = strlen(text), at;
    core_strbuf_init(&cas);
    header(&cas, FMT_MSX_CAS_ASCII, name);
    for (at = 0; at <= length; at += ASCII_BLOCK) {
        uint8_t b[ASCII_BLOCK];
        size_t n = length - at < ASCII_BLOCK ? length - at : ASCII_BLOCK;
        memset(b, ASCII_END, sizeof b);
        memcpy(b, text + at, n);
        block(&cas, b, sizeof b);
    }
    return take(&cas, size);
}
