/*
 * core/zip.c - Reading ZIP archives (see zip.h).
 */
#include "core/zip.h"

#include "core/alloc.h"
#include "core/checksum.h"
#include "core/inflate.h"

#include <string.h>

#define LOCAL_SIG     0x04034B50u
#define CENTRAL_SIG   0x02014B50u
#define END_SIG       0x06054B50u
#define LOCAL_SIZE    30u
#define CENTRAL_SIZE  46u
#define END_SIZE      22u
#define COMMENT_MAX   0xFFFFu

#define FLAG_ENCRYPTED 0x0001u

static uint32_t u16(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8;
}

static uint32_t u32(const uint8_t *p)
{
    return u16(p) | u16(p + 2) << 16;
}

/* ---- The archive ---------------------------------------------------------------- */

bool core_zip_is_zip(const uint8_t *data, size_t size)
{
    return size >= 4 && (u32(data) == LOCAL_SIG || (size >= END_SIZE && u32(data) == END_SIG));
}

CoreStatus core_zip_open(CoreZip *zip, const uint8_t *data, size_t size, CoreError *err)
{
    size_t at, lowest;
    const uint8_t *end = NULL;
    memset(zip, 0, sizeof *zip);
    if (size < END_SIZE) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "not a ZIP archive");
    }
    /* the end record: the last one whose comment reaches the end */
    lowest = size - END_SIZE > COMMENT_MAX ? size - END_SIZE - COMMENT_MAX : 0;
    for (at = size - END_SIZE + 1; at-- > lowest && end == NULL;) {
        if (u32(data + at) == END_SIG && at + END_SIZE + u16(data + at + 20) == size) {
            end = data + at;
        }
    }
    if (end == NULL) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "not a ZIP archive (no end record)");
    }
    if (u16(end + 4) != 0 || u16(end + 6) != 0 || u16(end + 8) != u16(end + 10)) {
        return core_error_set(err, CORE_STATUS_UNSUPPORTED, "a ZIP archive split in parts");
    }
    if (u16(end + 10) == 0xFFFFu || u32(end + 16) == 0xFFFFFFFFu) {
        return core_error_set(err, CORE_STATUS_UNSUPPORTED, "a ZIP64 archive");
    }
    zip->data = data;
    zip->size = size;
    zip->directory = u32(end + 16);
    zip->count = u16(end + 10);
    if (zip->directory > (size_t)(end - data) ||
        u32(end + 12) > (size_t)(end - data) - zip->directory) {
        memset(zip, 0, sizeof *zip);
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "a broken ZIP archive (directory)");
    }
    return CORE_STATUS_OK;
}

CoreStatus core_zip_entry(const CoreZip *zip, size_t index, CoreZipEntry *out, CoreError *err)
{
    size_t at = zip->directory, i;
    const uint8_t *p = NULL;
    memset(out, 0, sizeof *out);
    for (i = 0; i <= index; i++) {   /* records vary in size: walked from the first */
        if (i > 0) {
            at += CENTRAL_SIZE + u16(p + 28) + u16(p + 30) + u16(p + 32);
        }
        if (index >= zip->count || at > zip->size || zip->size - at < CENTRAL_SIZE ||
            u32(zip->data + at) != CENTRAL_SIG) {
            return core_error_set(err, CORE_STATUS_PARSE_ERROR,
                                  "a broken ZIP archive (entry %zu)", i);
        }
        p = zip->data + at;
    }
    if (zip->size - at - CENTRAL_SIZE < u16(p + 28)) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "a broken ZIP archive (a name)");
    }
    out->name = core_str_make((const char *)p + CENTRAL_SIZE, u16(p + 28));
    out->is_dir = out->name.len > 0 && out->name.ptr[out->name.len - 1] == '/';
    out->flags = (uint16_t)u16(p + 8);
    out->method = (uint16_t)u16(p + 10);
    out->crc = u32(p + 16);
    out->packed_size = u32(p + 20);
    out->size = u32(p + 24);
    out->local = u32(p + 42);
    return CORE_STATUS_OK;
}

/* Where the entry's packed bytes are. */
static CoreStatus packed_bytes(const CoreZip *zip, const CoreZipEntry *e, const uint8_t **out,
                               CoreError *err)
{
    const uint8_t *p = zip->data + e->local;
    size_t start;
    if (e->local > zip->size || zip->size - e->local < LOCAL_SIZE || u32(p) != LOCAL_SIG) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR,
                              "a broken ZIP archive (%.*s)", (int)e->name.len, e->name.ptr);
    }
    start = e->local + LOCAL_SIZE + u16(p + 26) + u16(p + 28);
    if (start > zip->size || zip->size - start < e->packed_size) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR, "%.*s: cut short in the archive",
                              (int)e->name.len, e->name.ptr);
    }
    *out = zip->data + start;
    return CORE_STATUS_OK;
}

CoreStatus core_zip_extract(const CoreZip *zip, const CoreZipEntry *e, uint8_t **data,
                            size_t *size, CoreError *err)
{
    const uint8_t *packed = NULL;
    uint8_t *bytes;
    size_t got = 0;
    CoreStatus status;
    *data = NULL;
    *size = 0;
    if (e->flags & FLAG_ENCRYPTED) {
        return core_error_set(err, CORE_STATUS_UNSUPPORTED, "%.*s: encrypted",
                              (int)e->name.len, e->name.ptr);
    }
    if (e->method != 0 && e->method != 8) {
        return core_error_set(err, CORE_STATUS_UNSUPPORTED,
                              "%.*s: compressed with method %u (only stored and deflated)",
                              (int)e->name.len, e->name.ptr, (unsigned)e->method);
    }
    status = packed_bytes(zip, e, &packed, err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    bytes = (uint8_t *)core_try_alloc((size_t)e->size + 1u);
    if (bytes == NULL) {
        return core_error_set(err, CORE_STATUS_OUT_OF_MEMORY, "%.*s: %lu bytes",
                              (int)e->name.len, e->name.ptr, (unsigned long)e->size);
    }
    if (e->method == 0) {
        if (e->packed_size != e->size) {
            status = core_error_set(err, CORE_STATUS_PARSE_ERROR, "%.*s: sizes differ",
                                    (int)e->name.len, e->name.ptr);
        } else {
            memcpy(bytes, packed, e->size);
            got = e->size;
        }
    } else {
        status = core_inflate(packed, e->packed_size, bytes, e->size, &got, err);
    }
    if (status == CORE_STATUS_OK && (got != e->size || core_crc32(0, bytes, got) != e->crc)) {
        status = core_error_set(err, CORE_STATUS_PARSE_ERROR, "%.*s: damaged (CRC)",
                                (int)e->name.len, e->name.ptr);
    }
    if (status != CORE_STATUS_OK) {
        core_free(bytes);
        return status;
    }
    bytes[got] = 0;
    *data = bytes;
    *size = got;
    return CORE_STATUS_OK;
}
