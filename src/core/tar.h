/*
 * core/tar.h - Reading tar archives as a stream, our own (D-001): the
 * .tar.xz of toolchains (D-054) go through core/xz into this reader in
 * pieces, and it tells a sink about each entry and its data.
 *
 * Formats: POSIX ustar (with its prefix), GNU (long names and link names,
 * numbers in base 256) and pax (per-entry `path`, `linkpath` and `size`;
 * global headers are read and ignored). Each header's checksum is
 * checked. The archive ends at its first zero block; whatever follows it
 * is ignored.
 *
 * Entries told: files, directories, symbolic and hard links. Character
 * and block devices, FIFOs and other kinds are skipped (their data too);
 * GNU sparse files fail with CORE_STATUS_UNSUPPORTED. Paths are given as
 * stored, '/' between parts: whether one is safe to write is the caller's
 * to decide.
 *
 * Ownership: CoreTar copies the sink; what an entry points to lives until
 * the next call to core_tar_feed. Thread-safety: one reader per thread.
 */
#ifndef CORE_TAR_H
#define CORE_TAR_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

typedef enum CoreTarType {
    CORE_TAR_FILE,
    CORE_TAR_DIR,
    CORE_TAR_SYMLINK,
    CORE_TAR_HARDLINK
} CoreTarType;

typedef struct CoreTarEntry {
    const char *path;
    const char *link;           /* where a link points ("" for others) */
    CoreTarType type;
    uint32_t    mode;           /* permission bits (07777) */
    uint64_t    size;           /* bytes of a file's data (0 for others) */
} CoreTarEntry;

/* What the reader tells, in order: `entry`, then `data` (files only, in
 * pieces), then `end`. A status other than OK stops the reader with it. */
typedef struct CoreTarSink {
    void *user;
    CoreStatus (*entry)(void *user, const CoreTarEntry *entry, CoreError *err);
    CoreStatus (*data)(void *user, const uint8_t *data, size_t size, CoreError *err);
    CoreStatus (*end)(void *user, CoreError *err);
} CoreTarSink;

typedef struct CoreTar CoreTar;

CoreTar *core_tar_create(const CoreTarSink *sink);
void core_tar_destroy(CoreTar *tar);

/* Reads `size` more bytes of the archive. After an error every call fails
 * again. */
CoreStatus core_tar_feed(CoreTar *tar, const uint8_t *data, size_t size, CoreError *err);

/* At the end of the input: OK if the archive ended (its zero block, or at
 * least between entries), CORE_STATUS_PARSE_ERROR if it was cut short. */
CoreStatus core_tar_finish(CoreTar *tar, CoreError *err);

CORE_EXTERN_C_END

#endif /* CORE_TAR_H */
