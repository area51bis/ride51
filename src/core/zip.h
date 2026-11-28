/*
 * core/zip.h - Reading ZIP archives in memory (PKWARE's APPNOTE), our own
 * (D-001): programs for the old machines mostly come zipped.
 *
 * The archive is read through its central directory (found from the end
 * record), so entries written with a data descriptor are read too. An
 * entry is stored (method 0) or deflated (method 8, core/inflate) and its
 * CRC-32 (core/checksum) is checked when it is extracted.
 *
 * Limits: no ZIP64 (archives and entries under 4 GB), no encrypted
 * entries, no other methods (they fail with CORE_STATUS_UNSUPPORTED);
 * names are given as stored (UTF-8 when the entry says so, else usually
 * CP437; only ASCII names compare the same either way).
 *
 * Ownership: CoreZip and the names of its entries borrow the archive's
 * bytes, which must outlive them. Thread-safety: reentrant.
 */
#ifndef CORE_ZIP_H
#define CORE_ZIP_H

#include "core/status.h"
#include "core/str.h"

CORE_EXTERN_C_BEGIN

typedef struct CoreZip {
    const uint8_t *data;
    size_t         size;
    size_t         directory;   /* offset of the central directory */
    size_t         count;       /* entries */
} CoreZip;

typedef struct CoreZipEntry {
    CoreStr  name;              /* the path inside the archive, '/' between parts */
    bool     is_dir;            /* the name ends with '/' */
    uint16_t method;
    uint16_t flags;
    uint32_t crc;
    uint32_t packed_size;
    uint32_t size;              /* extracted */
    size_t   local;             /* offset of its local header */
} CoreZipEntry;

/* True if `data` starts as a ZIP archive does (a local header, or the end
 * record of an empty archive). */
bool core_zip_is_zip(const uint8_t *data, size_t size);

/* Finds the central directory. CORE_STATUS_PARSE_ERROR when it is not a
 * ZIP archive or is cut short; CORE_STATUS_UNSUPPORTED for ZIP64 and
 * archives split in parts. */
CoreStatus core_zip_open(CoreZip *zip, const uint8_t *data, size_t size, CoreError *err);

/* Entry `index` (< zip->count), in the central directory's order. */
CoreStatus core_zip_entry(const CoreZip *zip, size_t index, CoreZipEntry *out, CoreError *err);

/* The entry's bytes in a new buffer (core_free; one byte more than *size,
 * a 0, so text can be read as a C string), its CRC-32 checked. Large
 * entries use core_try_alloc. */
CoreStatus core_zip_extract(const CoreZip *zip, const CoreZipEntry *entry, uint8_t **data,
                            size_t *size, CoreError *err);

CORE_EXTERN_C_END

#endif /* CORE_ZIP_H */
