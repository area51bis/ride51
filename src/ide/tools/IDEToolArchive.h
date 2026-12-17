/*
 * ide/tools/IDEToolArchive.h - Unpacking a tool's archive (D-054): a
 * .tar.xz read as a stream (core/xz into core/tar, so a 500 MB archive is
 * never in memory) or a ZIP (core/zip, read whole), into a directory,
 * keeping only the part of it the catalog names (IDEToolDownload: its
 * root and its keep list).
 *
 * Safety: a path that would leave the directory (absolute, "..", see
 * IDEToolManifest::safePath) fails the whole archive, as do links (no
 * archive of the catalog has them, and a link could point out). Files of
 * a tar keep their execute permission; ZIP archives carry none (the
 * catalog's are for Windows).
 *
 * Ownership: nothing kept. Thread-safety: any thread (the installer's
 * worker); `done` and `cancel` are shared with the thread that watches.
 */
#ifndef IDE_TOOLS_TOOL_ARCHIVE_H
#define IDE_TOOLS_TOOL_ARCHIVE_H

#include "core/atomic.h"
#include "core/str.h"
#include "ide/tools/IDETools.h"

class IDEToolArchive {
public:
    /* Where the archive's entry `stored` goes below the tool's root, in
     * `out`; *keep false if it is not installed (outside the root, not in
     * the keep list, the root itself). False with `err` if it is unsafe. */
    static bool mapPath(const char *stored, const IDEToolDownload &download, CoreStrBuf *out,
                        bool *keep, CoreError *err);

    /* Unpacks `archive` into `dest` (created). `files` and `dirs` are set
     * to every file and directory written (relative paths). `done`
     * counts the archive's bytes read; a non-zero `cancel` stops it with
     * CORE_STATUS_CANCELLED. On failure part of `dest` may be written. */
    static CoreStatus unpack(const char *archive, const IDEToolDownload &download,
                             const char *dest, UIStringList *files, UIStringList *dirs,
                             CoreAtomicI64 *done, const CoreAtomicI32 *cancel, CoreError *err);

    /* The state of one unpacking (internal to the .cpp). */
    struct Unpacking;

private:
    static CoreStatus unpackTarXz(Unpacking &u, const char *archive, CoreError *err);
    static CoreStatus unpackTarGz(Unpacking &u, const char *archive, CoreError *err);
    static CoreStatus unpackZip(Unpacking &u, const char *archive, CoreError *err);
};

#endif /* IDE_TOOLS_TOOL_ARCHIVE_H */
