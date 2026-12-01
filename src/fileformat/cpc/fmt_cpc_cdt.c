/*
 * fileformat/cpc/fmt_cpc_cdt.c - A CPC tape with files (see fmt_cpc_cdt.h).
 */
#include "fileformat/cpc/fmt_cpc_cdt.h"

#include "core/str.h"

#include <string.h>

#define CDT_ZERO    1167u    /* 3.5 MHz T-states: a 0 bit's pulses at 1000 baud (333 µs) */
#define CDT_ONE     2333u    /* a 1 bit's, and the leader's */
#define CDT_LEADER  4096u    /* pulses: 2048 bits of 1 */
#define CDT_TRAILER 8u       /* bytes of FFh after the last segment */
#define CDT_SEGMENT FMT_CPC_CDT_SEGMENT
#define CDT_BLOCK   2048u
#define CDT_START_PAUSE 3000u  /* ms */

static void put(CoreStrBuf *b, unsigned value, unsigned bytes)
{
    unsigned i;
    for (i = 0; i < bytes; i++) {
        core_strbuf_append_char(b, (char)(value >> (8u * i)));
    }
}

/* The header's fields. */
#define H_BLOCK       16u
#define H_LAST        17u
#define H_TYPE        18u
#define H_LENGTH      19u
#define H_LOAD        21u
#define H_FIRST       23u
#define H_FILE_LENGTH 24u
#define H_EXEC        26u

static void put_word(uint8_t *at, unsigned value)
{
    at[0] = (uint8_t)(value & 0xFFu);
    at[1] = (uint8_t)(value >> 8);
}

static uint16_t word(const uint8_t *at)
{
    return (uint16_t)(at[0] | at[1] << 8);
}

/* The firmware's CRC: X^16+X^12+X^5+1 from FFFFh, inverted. */
static unsigned cdt_crc(const uint8_t *bytes)
{
    unsigned crc = 0xFFFFu, i, bit;
    for (i = 0; i < CDT_SEGMENT; i++) {
        crc ^= (unsigned)bytes[i] << 8;
        for (bit = 0; bit < 8; bit++) {
            crc = (crc & 0x8000u) ? ((crc << 1) ^ 0x1021u) & 0xFFFFu : (crc << 1) & 0xFFFFu;
        }
    }
    return crc ^ 0xFFFFu;
}

/* A record as a turbo block (11h): leader, a 0 bit, `sync`, the segments
 * of `data` each with its CRC (high byte first), the trailer. */
static void cdt_record(CoreStrBuf *b, uint8_t sync, const uint8_t *data, size_t length,
                       unsigned pause)
{
    unsigned segments = (unsigned)((length + CDT_SEGMENT - 1u) / CDT_SEGMENT), i;
    put(b, 0x11, 1);
    put(b, CDT_ONE, 2);
    put(b, CDT_ZERO, 2);
    put(b, CDT_ZERO, 2);
    put(b, CDT_ZERO, 2);
    put(b, CDT_ONE, 2);
    put(b, CDT_LEADER, 2);
    put(b, 8, 1);
    put(b, pause, 2);
    put(b, 1u + segments * (CDT_SEGMENT + 2u) + CDT_TRAILER, 3);
    put(b, sync, 1);
    for (i = 0; i < segments; i++) {
        uint8_t segment[CDT_SEGMENT];
        size_t at = (size_t)i * CDT_SEGMENT, n = CORE_MIN(length - at, (size_t)CDT_SEGMENT);
        unsigned crc;
        memset(segment, 0, sizeof segment);
        memcpy(segment, data + at, n);
        crc = cdt_crc(segment);
        core_strbuf_append(b, (const char *)segment, CDT_SEGMENT);
        put(b, crc >> 8, 1);
        put(b, crc & 0xFFu, 1);
    }
    for (i = 0; i < CDT_TRAILER; i++) {
        put(b, 0xFF, 1);
    }
}

/* A file's 2 KB blocks: a header record and a data record each. */
static void cdt_put_file(CoreStrBuf *b, const FmtCpcCdtFile *f)
{
    size_t at = 0;
    unsigned block = 1;
    do {
        uint8_t header[FMT_CPC_CDT_HEADER];
        size_t n = CORE_MIN(f->length - at, (size_t)CDT_BLOCK);
        uint16_t load = (uint16_t)(f->load + at);
        memset(header, 0, sizeof header);
        memcpy(header, f->name, CORE_MIN(strlen(f->name), (size_t)16));
        header[H_BLOCK] = (uint8_t)block;
        header[H_LAST] = at + n == f->length ? 0xFFu : 0x00u;
        header[H_TYPE] = (uint8_t)f->type;
        put_word(header + H_LENGTH, (unsigned)n);
        put_word(header + H_LOAD, load);
        header[H_FIRST] = at == 0 ? 0xFFu : 0x00u;
        put_word(header + H_FILE_LENGTH, (unsigned)f->length);
        put_word(header + H_EXEC, f->exec);
        cdt_record(b, FMT_CPC_CDT_SYNC_HEADER, header, sizeof header, 10);
        cdt_record(b, FMT_CPC_CDT_SYNC_DATA, f->data + at, n, 2500);
        at += n;
        block++;
    } while (at < f->length);
}

uint8_t *fmt_cpc_cdt_files(const FmtCpcCdtFile *files, unsigned count, size_t *size)
{
    CoreStrBuf b;
    unsigned i;
    core_strbuf_init(&b);
    core_strbuf_append(&b, "ZXTape!\x1A\x01\x14", 10);
    put(&b, 0x20, 1);              /* 3 s of silence first, as 2CDT begins a tape: */
    put(&b, CDT_START_PAUSE, 2);   /* the firmware lets the motor come up to speed */
    for (i = 0; i < count; i++) {
        cdt_put_file(&b, &files[i]);
    }
    *size = b.len;
    return (uint8_t *)b.data;
}

uint8_t *fmt_cpc_cdt_file(const char *name, unsigned type, uint16_t load, uint16_t exec,
                          const uint8_t *data, size_t length, size_t *size)
{
    FmtCpcCdtFile file = { name, type, load, exec, data, length };
    return fmt_cpc_cdt_files(&file, 1, size);
}

bool fmt_cpc_cdt_record(const uint8_t *record, size_t size, uint8_t sync, size_t count,
                        uint8_t *out)
{
    size_t segments = (count + CDT_SEGMENT - 1u) / CDT_SEGMENT, s;
    if (size < 1u + segments * (CDT_SEGMENT + 2u) || record[0] != sync) {
        return false;
    }
    for (s = 0; s < segments; s++) {
        const uint8_t *segment = record + 1u + s * (CDT_SEGMENT + 2u);
        size_t n = CORE_MIN(count - s * CDT_SEGMENT, (size_t)CDT_SEGMENT);
        if (cdt_crc(segment) != ((unsigned)segment[CDT_SEGMENT] << 8 | segment[CDT_SEGMENT + 1u])) {
            return false;
        }
        memcpy(out + s * CDT_SEGMENT, segment, n);
    }
    return true;
}

void fmt_cpc_cdt_header_read(const uint8_t header[FMT_CPC_CDT_HEADER], FmtCpcCdtHeader *out)
{
    out->block = header[H_BLOCK];
    out->first = header[H_FIRST] != 0;
    out->last = header[H_LAST] != 0;
    out->type = header[H_TYPE];
    out->length = word(header + H_LENGTH);
    out->load = word(header + H_LOAD);
    out->file_length = word(header + H_FILE_LENGTH);
    out->exec = word(header + H_EXEC);
}
