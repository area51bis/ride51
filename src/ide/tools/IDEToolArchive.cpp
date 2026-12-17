#include "ide/tools/IDEToolArchive.h"

#include "core/alloc.h"
#include "core/inflate.h"
#include "core/path.h"
#include "core/tar.h"
#include "core/xz.h"
#include "core/zip.h"
#include "ide/tools/IDEToolManifest.h"
#include "plat/fs.h"

#include <string.h>

enum {
    READ_CHUNK = 1 << 20,           /* bytes of the archive read at a time */
    OUT_CHUNK = 1 << 16,
    DICT_MAX = 64 << 20             /* xz -9 */
};

/* ---- Paths ------------------------------------------------------------------ */

static bool startsWithDir(const char *path, const char *dir, size_t dirLen)
{
    return strncmp(path, dir, dirLen) == 0 && path[dirLen] == '/';
}

bool IDEToolArchive::mapPath(const char *stored, const IDEToolDownload &download,
                             CoreStrBuf *out, bool *keep, CoreError *err)
{
    const char *p = stored;
    size_t len, rootLen = strlen(download.root);
    CoreStrBuf rel;
    bool ok = true;

    *keep = false;
    core_strbuf_clear(out);
    while (p[0] == '.' && p[1] == '/') {
        p += 2;
        while (*p == '/') {
            p++;
        }
    }
    len = strlen(p);
    while (len > 0 && p[len - 1] == '/') {
        len--;  /* a directory's */
    }
    if (len == 0 || (len == 1 && p[0] == '.')) {
        return true;    /* the archive's own root */
    }
    core_strbuf_init(&rel);
    core_strbuf_append(&rel, p, len);
    if (!IDEToolManifest::safePath(core_strbuf_cstr(&rel))) {
        core_error_set(err, CORE_STATUS_ACCESS_DENIED, "the archive has an unsafe path: %s",
                       stored);
        ok = false;
    } else {
        const char *r = core_strbuf_cstr(&rel);
        if (rootLen > 0) {
            r = startsWithDir(r, download.root, rootLen) ? r + rootLen + 1 : NULL;
        }
        if (r && download.keep) {
            const char *const *k;
            bool listed = false;
            for (k = download.keep; *k && !listed; k++) {
                size_t kLen = strlen(*k);
                if (kLen > 0 && (*k)[kLen - 1] == '/') {
                    listed = (strlen(r) == kLen - 1 && strncmp(r, *k, kLen - 1) == 0) ||
                             startsWithDir(r, *k, kLen - 1);
                } else {
                    listed = strcmp(r, *k) == 0;
                }
            }
            if (!listed) {
                r = NULL;
            }
        }
        if (r) {
            core_strbuf_append_cstr(out, r);
            *keep = true;
        }
    }
    core_strbuf_fini(&rel);
    return ok;
}

/* ---- Writing -------------------------------------------------------------------- */

struct IDEToolArchive::Unpacking {
    const IDEToolDownload *download;
    const char            *dest;
    UIStringList          *files;
    UIStringList          *dirs;
    CoreAtomicI64         *done;
    const CoreAtomicI32   *cancel;
    PlatFile              *file;         /* the file being written */
    CoreStrBuf             target;       /* its path */
    bool                   executable;
    CoreStrBuf             rel;
};

static void fullPath(const IDEToolArchive::Unpacking &u, CoreStr rel, CoreStrBuf *out)
{
    core_strbuf_clear(out);
    core_strbuf_append_cstr(out, u.dest);
    core_path_append(out, rel);
}

static bool cancelled(const CoreAtomicI32 *cancel)
{
    return cancel && core_atomic_load_i32(cancel) != 0;
}

static CoreStatus cancelledError(CoreError *err)
{
    return core_error_set(err, CORE_STATUS_CANCELLED, "cancelled");
}

/* Creates the directory `rel` and those above it, each once. */
static CoreStatus ensureDir(IDEToolArchive::Unpacking &u, CoreStr rel, CoreError *err)
{
    UIString name(rel.ptr, rel.len);
    CoreStrBuf full;
    CoreStatus status;
    if (rel.len == 0 || u.dirs->find(name.cStr()) >= 0) {
        return CORE_STATUS_OK;
    }
    status = ensureDir(u, core_path_parent(rel), err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    core_strbuf_init(&full);
    fullPath(u, rel, &full);
    status = plat_dir_create(core_strbuf_cstr(&full), err);
    if (status == CORE_STATUS_ALREADY_EXISTS) {
        PlatFileInfo info;
        status = plat_file_info(core_strbuf_cstr(&full), &info, err) == CORE_STATUS_OK &&
                         info.is_dir
                     ? CORE_STATUS_OK
                     : core_error_set(err, CORE_STATUS_ALREADY_EXISTS, "%s is not a directory",
                                      core_strbuf_cstr(&full));
    }
    core_strbuf_fini(&full);
    if (status == CORE_STATUS_OK) {
        u.dirs->add(name.cStr());
    }
    return status;
}


static CoreStatus openFile(IDEToolArchive::Unpacking &u, const char *rel, bool executable,
                           CoreError *err)
{
    CoreStatus status = ensureDir(u, core_path_parent(core_str_from_cstr(rel)), err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    fullPath(u, core_str_from_cstr(rel), &u.target);
    status = plat_file_open(core_strbuf_cstr(&u.target),
                            PLAT_FILE_WRITE | PLAT_FILE_CREATE | PLAT_FILE_TRUNCATE, &u.file, err);
    if (status == CORE_STATUS_OK) {
        u.executable = executable;
        if (u.files->find(rel) < 0) {
            u.files->add(rel);
        }
    }
    return status;
}

static CoreStatus closeFile(IDEToolArchive::Unpacking &u, CoreError *err)
{
    CoreStatus status = CORE_STATUS_OK;
    if (u.file) {
        plat_file_close(u.file);
        u.file = NULL;
        if (u.executable) {
            status = plat_file_set_executable(core_strbuf_cstr(&u.target), err);
        }
    }
    return status;
}

/* ---- tar.xz ---------------------------------------------------------------------- */

static CoreStatus tarEntry(void *user, const CoreTarEntry *e, CoreError *err)
{
    IDEToolArchive::Unpacking &u = *(IDEToolArchive::Unpacking *)user;
    bool keep;
    if (cancelled(u.cancel)) {
        return cancelledError(err);
    }
    if (!IDEToolArchive::mapPath(e->path, *u.download, &u.rel, &keep, err)) {
        return err ? err->code : CORE_STATUS_ACCESS_DENIED;
    }
    if (!keep) {
        return CORE_STATUS_OK;
    }
    switch (e->type) {
    case CORE_TAR_DIR:
        return ensureDir(u, core_strbuf_view(&u.rel), err);
    case CORE_TAR_FILE:
        return openFile(u, core_strbuf_cstr(&u.rel), (e->mode & 0111u) != 0,
                                        err);
    default:
        return core_error_set(err, CORE_STATUS_UNSUPPORTED,
                              "the archive has a link, which tools may not have: %s", e->path);
    }
}

static CoreStatus tarData(void *user, const uint8_t *data, size_t size, CoreError *err)
{
    IDEToolArchive::Unpacking &u = *(IDEToolArchive::Unpacking *)user;
    return u.file ? plat_file_write(u.file, data, size, err) : CORE_STATUS_OK;
}

static CoreStatus tarEnd(void *user, CoreError *err)
{
    return closeFile(*(IDEToolArchive::Unpacking *)user, err);
}

/* A tar reader whose entries go where `u` says. */
static CoreTar *createTar(IDEToolArchive::Unpacking &u)
{
    CoreTarSink sink;
    sink.user = &u;
    sink.entry = tarEntry;
    sink.data = tarData;
    sink.end = tarEnd;
    return core_tar_create(&sink);
}

/* The tar's end checked (when all went well), the file it was writing closed; `status`
 * goes on. */
static CoreStatus finishTar(IDEToolArchive::Unpacking &u, CoreTar *tar, CoreStatus status,
                            CoreError *err)
{
    if (status == CORE_STATUS_OK) {
        status = core_tar_finish(tar, err);
    }
    if (u.file) {
        plat_file_close(u.file);
        u.file = NULL;
    }
    core_tar_destroy(tar);
    return status;
}

CoreStatus IDEToolArchive::unpackTarXz(Unpacking &u, const char *archive, CoreError *err)
{
    CoreTar *tar;
    CoreXz *xz;
    PlatFile *in = NULL;
    uint8_t *chunk, *out;
    CoreStatus status;

    status = plat_file_open(archive, PLAT_FILE_READ, &in, err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    tar = createTar(u);
    xz = core_xz_create(DICT_MAX);
    chunk = (uint8_t *)core_alloc(READ_CHUNK);
    out = (uint8_t *)core_alloc(OUT_CHUNK);
    for (;;) {
        size_t got = 0, at = 0;
        status = plat_file_read(in, chunk, READ_CHUNK, &got, err);
        if (status != CORE_STATUS_OK || got == 0) {
            break;
        }
        core_atomic_add_i64(u.done, (int64_t)got);
        while (status == CORE_STATUS_OK) {
            size_t used, made;
            status = core_xz_decode(xz, chunk + at, got - at, &used, out, OUT_CHUNK, &made, err);
            at += used;
            if (status == CORE_STATUS_OK && made > 0) {
                status = core_tar_feed(tar, out, made, err);
            }
            if (at == got && made < OUT_CHUNK) {
                break;
            }
        }
        if (status == CORE_STATUS_OK && cancelled(u.cancel)) {
            status = cancelledError(err);
        }
        if (status != CORE_STATUS_OK) {
            break;
        }
    }
    if (status == CORE_STATUS_OK) {
        status = core_xz_finish(xz, err);
    }
    status = finishTar(u, tar, status, err);
    core_free(out);
    core_free(chunk);
    core_xz_destroy(xz);
    plat_file_close(in);
    return status;
}

/* ---- tar.gz: the archive inflated whole (gzip keeps its size), then read as a tar ---- */

CoreStatus IDEToolArchive::unpackTarGz(Unpacking &u, const char *archive, CoreError *err)
{
    char *bytes = NULL;
    uint8_t *out;
    size_t size = 0, capacity, made = 0, at;
    CoreStatus status = plat_file_read_all(archive, &bytes, &size, err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    capacity = core_gzip_size((const uint8_t *)bytes, size);
    out = (uint8_t *)core_alloc(capacity > 0 ? capacity : 1);
    status = core_gzip_inflate((const uint8_t *)bytes, size, out, capacity, &made, err);
    core_free(bytes);
    CoreTar *tar = createTar(u);
    for (at = 0; status == CORE_STATUS_OK && at < made; at += OUT_CHUNK) {
        size_t n = made - at < (size_t)OUT_CHUNK ? made - at : (size_t)OUT_CHUNK;
        status = core_tar_feed(tar, out + at, n, err);
        core_atomic_store_i64(u.done, (int64_t)((double)size * (double)at / (double)made));
        if (status == CORE_STATUS_OK && cancelled(u.cancel)) {
            status = cancelledError(err);
        }
    }
    core_atomic_store_i64(u.done, (int64_t)size);
    core_free(out);
    return finishTar(u, tar, status, err);
}

/* ---- ZIP ----------------------------------------------------------------------------- */

CoreStatus IDEToolArchive::unpackZip(Unpacking &u, const char *archive, CoreError *err)
{
    char *bytes = NULL;
    size_t size = 0, i;
    CoreZip zip;
    CoreStatus status = plat_file_read_all(archive, &bytes, &size, err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    status = core_zip_open(&zip, (const uint8_t *)bytes, size, err);
    for (i = 0; status == CORE_STATUS_OK && i < zip.count; i++) {
        CoreZipEntry e;
        UIString name;
        bool keep;
        status = core_zip_entry(&zip, i, &e, err);
        if (status != CORE_STATUS_OK) {
            break;
        }
        if (cancelled(u.cancel)) {
            status = cancelledError(err);
            break;
        }
        core_atomic_store_i64(u.done, (int64_t)e.local);
        name.set(e.name.ptr, e.name.len);
        if (!mapPath(name.cStr(), *u.download, &u.rel, &keep, err)) {
            status = err ? err->code : CORE_STATUS_ACCESS_DENIED;
        } else if (keep && e.is_dir) {
            status = ensureDir(u, core_strbuf_view(&u.rel), err);
        } else if (keep) {
            uint8_t *data = NULL;
            size_t length = 0;
            status = core_zip_extract(&zip, &e, &data, &length, err);
            if (status == CORE_STATUS_OK) {
                status = openFile(u, core_strbuf_cstr(&u.rel), false, err);
            }
            if (status == CORE_STATUS_OK) {
                status = plat_file_write(u.file, data, length, err);
            }
            if (u.file) {
                CoreStatus closed = closeFile(u, err);
                status = status == CORE_STATUS_OK ? closed : status;
            }
            core_free(data);
        }
    }
    core_atomic_store_i64(u.done, (int64_t)size);
    core_free(bytes);
    return status;
}

/* ---- Public ---------------------------------------------------------------------------- */

CoreStatus IDEToolArchive::unpack(const char *archive, const IDEToolDownload &download,
                                  const char *dest, UIStringList *files, UIStringList *dirs,
                                  CoreAtomicI64 *done, const CoreAtomicI32 *cancel,
                                  CoreError *err)
{
    Unpacking u;
    CoreStatus status;
    files->clear();
    dirs->clear();
    u.download = &download;
    u.dest = dest;
    u.files = files;
    u.dirs = dirs;
    u.done = done;
    u.cancel = cancel;
    u.file = NULL;
    u.executable = false;
    core_strbuf_init(&u.target);
    core_strbuf_init(&u.rel);
    status = plat_dir_create_all(dest, err);
    /* by IDEToolArchiveFormat */
    static CoreStatus (*const UNPACK[IDE_TOOL_ARCHIVE_FORMATS])(Unpacking &, const char *,
                                                                CoreError *) = {
        unpackTarXz, unpackTarGz, unpackZip
    };
    if (status == CORE_STATUS_OK) {
        status = UNPACK[download.format](u, archive, err);
    }
    core_strbuf_fini(&u.target);
    core_strbuf_fini(&u.rel);
    return status;
}
