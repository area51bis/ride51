#include "ide/tools/IDEToolInstall.h"

#include "core/alloc.h"
#include "core/atomic.h"
#include "core/checksum.h"
#include "core/path.h"
#include "ide/tools/IDEToolArchive.h"
#include "ide/tools/IDEToolManifest.h"
#include "plat/fs.h"
#include "plat/process.h"
#include "plat/thread.h"

#include <stdlib.h>
#include <string.h>

enum {
    PUMP_NS = 100 * 1000 * 1000,   /* the worker looks at cancel() and the size this often */
    CHECK_CHUNK = 1 << 20
};

#define DOWNLOAD_DIR ".download"

/* What the UI thread and the worker share: the progress and cancel as
 * atomics; `finished` and `error` under the mutex; the rest set before the
 * worker starts and only read. */
struct IDEToolInstall::Shared {
    PlatMutex             *mutex;
    PlatThread            *thread;
    CoreAtomicI32          cancel;
    CoreAtomicI32          phase;
    CoreAtomicI64          done;
    CoreAtomicI64          total;
    const IDEToolInfo     *tool;
    const IDEToolDownload *download;
    char                  *installDir;
    bool                   allowFileUrls;
    bool                   finished;
    CoreError              error;
};

IDEToolInstallListener::~IDEToolInstallListener() {}

/* ---- Worker thread ---------------------------------------------------------- */

static void setPhase(IDEToolInstall::Shared *s, IDEToolInstall::Phase phase, uint64_t total);

struct Paths {
    CoreStrBuf downloads;   /* <tools>/.download */
    CoreStrBuf part;        /* the archive being downloaded */
    CoreStrBuf fresh;       /* the tool being unpacked */
    CoreStrBuf old;         /* the tool replaced, until it is removed */
    CoreStrBuf target;      /* <tools>/<id> */

    Paths(const char *installDir, const char *id)
    {
        core_strbuf_init(&downloads);
        core_strbuf_init(&part);
        core_strbuf_init(&fresh);
        core_strbuf_init(&old);
        core_strbuf_init(&target);
        core_strbuf_append_cstr(&downloads, installDir);
        core_path_append(&downloads, CORE_STR_LIT(DOWNLOAD_DIR));
        core_strbuf_append_fmt(&part, "%s/%s.part", downloads.data, id);
        core_strbuf_append_fmt(&fresh, "%s/%s.new", downloads.data, id);
        core_strbuf_append_fmt(&old, "%s/%s.old", downloads.data, id);
        core_strbuf_append_cstr(&target, installDir);
        core_path_append(&target, core_str_from_cstr(id));
    }
    ~Paths()
    {
        core_strbuf_fini(&downloads);
        core_strbuf_fini(&part);
        core_strbuf_fini(&fresh);
        core_strbuf_fini(&old);
        core_strbuf_fini(&target);
    }
};

static bool cancelled(IDEToolInstall::Shared *s)
{
    return core_atomic_load_i32(&s->cancel) != 0;
}

static void collect(PlatProcessStream stream, const char *data, size_t len, void *user)
{
    CORE_UNUSED(stream);
    core_strbuf_append((CoreStrBuf *)user, data, len);
}

/* The last line curl wrote ("curl: (22) The requested URL returned error: 404"). */
static void lastLine(const CoreStrBuf *output, CoreStrBuf *out)
{
    const char *text = output->data ? output->data : "";
    size_t end = output->len, start;
    while (end > 0 && (text[end - 1] == '\n' || text[end - 1] == '\r' || text[end - 1] == ' ')) {
        end--;
    }
    start = end;
    while (start > 0 && text[start - 1] != '\n') {
        start--;
    }
    core_strbuf_append(out, text + start, end - start);
}

static CoreStatus download(IDEToolInstall::Shared *s, const char *part, CoreError *err)
{
    const char *protocols = s->allowFileUrls ? "=https,file" : "=https";
    const char *argv[] = {
        "curl", "--fail", "--location", "--silent", "--show-error", "--proto", protocols,
        "--proto-redir", "=https", "--retry", "2", "--connect-timeout", "30", "--output", part,
        s->download->url, NULL,
    };
    PlatProcessDesc desc;
    PlatProcess *p;
    CoreStrBuf output, line;
    CoreStatus status = CORE_STATUS_OK;
    PlatFileInfo info;
    bool killed = false;
    int code;

    memset(&desc, 0, sizeof desc);
    desc.argv = argv;
    desc.merge_stderr = true;
    p = plat_process_spawn(&desc, err);
    if (!p) {
        if (err && err->code == CORE_STATUS_NOT_FOUND) {
            core_error_set(err, CORE_STATUS_NOT_FOUND,
                           "curl was not found: RIDE51 downloads tools with the system's curl");
        }
        return err ? err->code : CORE_STATUS_NOT_FOUND;
    }
    core_strbuf_init(&output);
    core_strbuf_init(&line);
    while (!plat_process_pump(p, PUMP_NS, collect, &output)) {
        if (plat_file_info(part, &info, NULL) == CORE_STATUS_OK) {
            core_atomic_store_i64(&s->done, (int64_t)info.size);
        }
        if (!killed && cancelled(s)) {
            plat_process_kill(p);
            killed = true;
        }
    }
    code = plat_process_exit_code(p);
    plat_process_destroy(p);
    lastLine(&output, &line);
    if (killed) {
        status = core_error_set(err, CORE_STATUS_CANCELLED, "cancelled");
    } else if (code != 0) {
        status = core_error_set(err, CORE_STATUS_IO_ERROR, "the download failed: %s",
                                line.len ? core_strbuf_cstr(&line) : "curl gave an error");
    } else if (plat_file_info(part, &info, err) != CORE_STATUS_OK) {
        status = err ? err->code : CORE_STATUS_IO_ERROR;
    } else if (s->download->size != 0 && info.size != s->download->size) {
        status = core_error_set(err, CORE_STATUS_PARSE_ERROR,
                                "the download has %.0f bytes, not %.0f", (double)info.size,
                                (double)s->download->size);
    }
    core_strbuf_fini(&output);
    core_strbuf_fini(&line);
    return status;
}

static CoreStatus check(IDEToolInstall::Shared *s, const char *part, CoreError *err)
{
    PlatFile *file;
    CoreSha256 sha;
    uint8_t digest[CORE_SHA256_SIZE];
    char hex[2 * CORE_SHA256_SIZE + 1];
    uint8_t *chunk;
    CoreStatus status = plat_file_open(part, PLAT_FILE_READ, &file, err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    chunk = (uint8_t *)core_alloc(CHECK_CHUNK);
    core_sha256_init(&sha);
    for (;;) {
        size_t got = 0;
        status = plat_file_read(file, chunk, CHECK_CHUNK, &got, err);
        if (status != CORE_STATUS_OK || got == 0) {
            break;
        }
        core_sha256_update(&sha, chunk, got);
        core_atomic_add_i64(&s->done, (int64_t)got);
        if (cancelled(s)) {
            status = core_error_set(err, CORE_STATUS_CANCELLED, "cancelled");
            break;
        }
    }
    core_free(chunk);
    plat_file_close(file);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    core_sha256_final(&sha, digest);
    core_sha256_hex(digest, hex);
    if (strcmp(hex, s->download->sha256) != 0) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR,
                              "the download is not the expected one (its SHA-256 is %s)", hex);
    }
    return CORE_STATUS_OK;
}

/* The tool's program must be where its descriptor says. */
static CoreStatus complete(const IDEToolInfo &tool, const char *root, CoreError *err)
{
    const IDEToolHost *host = IDETools::host(tool);
    CoreStrBuf program;
    PlatFileInfo info;
    CoreStatus status = CORE_STATUS_OK;
    core_strbuf_init(&program);
    core_strbuf_append_cstr(&program, root);
    core_path_append(&program, core_str_from_cstr(host ? host->bin : ""));
    core_path_append(&program, core_str_from_cstr(IDETools::program(tool)));
    core_strbuf_append_cstr(&program, IDETools::suffix(tool));
    if (plat_file_info(core_strbuf_cstr(&program), &info, NULL) != CORE_STATUS_OK || info.is_dir) {
        status = core_error_set(err, CORE_STATUS_NOT_FOUND, "the archive has no %s%s in %s",
                                IDETools::program(tool), IDETools::suffix(tool),
                                host ? host->bin : "?");
    }
    core_strbuf_fini(&program);
    return status;
}

static CoreStatus unpackAndDescribe(IDEToolInstall::Shared *s, const Paths &paths,
                                    CoreError *err)
{
    IDEToolManifest manifest;
    CoreStatus status = IDEToolArchive::unpack(paths.part.data, *s->download, paths.fresh.data,
                                               &manifest.files, &manifest.dirs, &s->done,
                                               &s->cancel, err);
    if (status == CORE_STATUS_OK) {
        status = complete(*s->tool, paths.fresh.data, err);
    }
    if (status == CORE_STATUS_OK) {
        manifest.id.set(s->tool->id);
        manifest.version.set(s->tool->version);
        manifest.sha256.set(s->download->sha256);
        status = manifest.write(paths.fresh.data, err);
    }
    return status;
}

static CoreStatus place(const Paths &paths, CoreError *err)
{
    PlatFileInfo info;
    bool replaces = plat_file_info(paths.target.data, &info, NULL) == CORE_STATUS_OK;
    CoreStatus status;
    if (replaces) {
        status = plat_dir_remove_tree(paths.old.data, err);
        if (status == CORE_STATUS_OK) {
            status = plat_file_rename(paths.target.data, paths.old.data, err);
        }
        if (status != CORE_STATUS_OK) {
            return status;
        }
    }
    status = plat_file_rename(paths.fresh.data, paths.target.data, err);
    if (status != CORE_STATUS_OK) {
        if (replaces) {
            plat_file_rename(paths.old.data, paths.target.data, NULL);
        }
        return status;
    }
    if (replaces) {
        plat_dir_remove_tree(paths.old.data, NULL);
    }
    return CORE_STATUS_OK;
}

static void setPhase(IDEToolInstall::Shared *s, IDEToolInstall::Phase phase, uint64_t total)
{
    core_atomic_store_i64(&s->done, 0);
    core_atomic_store_i64(&s->total, (int64_t)total);
    core_atomic_store_i32(&s->phase, (int32_t)phase);
}

int IDEToolInstall::work(void *user)
{
    Shared *s = (Shared *)user;
    Paths paths(s->installDir, s->tool->id);
    CoreError err;
    CoreStatus status;

    core_error_clear(&err);
    status = plat_dir_create_all(paths.downloads.data, &err);
    if (status == CORE_STATUS_OK) {
        plat_dir_remove_tree(paths.fresh.data, NULL);
        plat_dir_remove_tree(paths.part.data, NULL);
        setPhase(s, DOWNLOADING, s->download->size);
        status = download(s, paths.part.data, &err);
    }
    if (status == CORE_STATUS_OK) {
        setPhase(s, CHECKING, s->download->size);
        status = check(s, paths.part.data, &err);
    }
    if (status == CORE_STATUS_OK) {
        setPhase(s, UNPACKING, s->download->size);
        status = unpackAndDescribe(s, paths, &err);
    }
    if (status == CORE_STATUS_OK && cancelled(s)) {
        status = core_error_set(&err, CORE_STATUS_CANCELLED, "cancelled");
    }
    if (status == CORE_STATUS_OK) {
        setPhase(s, PLACING, 0);
        status = place(paths, &err);
    }
    plat_dir_remove_tree(paths.part.data, NULL);
    plat_dir_remove_tree(paths.fresh.data, NULL);
    plat_dir_remove(paths.downloads.data, NULL);   /* when nothing else is there */
    if (status == CORE_STATUS_OK) {
        core_error_clear(&err);
    }
    plat_mutex_lock(s->mutex);
    s->error = err;
    s->error.code = status;
    s->finished = true;
    plat_mutex_unlock(s->mutex);
    return 0;
}

/* ---- UI thread ---------------------------------------------------------------- */

IDEToolInstall::IDEToolInstall(AppLoop *loop, const char *installDir)
    : _loop(loop), _installDir(installDir), _shared(NULL), _tool(NULL), _listener(NULL),
      _timer(0), _allowFileUrls(false)
{
}

IDEToolInstall::~IDEToolInstall()
{
    if (_shared) {
        cancel();
        finish();
    }
}

bool IDEToolInstall::start(const IDEToolInfo &tool, const IDEToolDownload &download,
                           IDEToolInstallListener *listener)
{
    Shared *s;
    CoreError err;
    size_t len;

    if (_shared) {
        return false;
    }
    s = (Shared *)core_alloc(sizeof *s);
    memset(s, 0, sizeof *s);
    s->mutex = plat_mutex_create();
    s->tool = &tool;
    s->download = &download;
    len = strlen(_installDir.cStr()) + 1;
    s->installDir = (char *)memcpy(core_alloc(len), _installDir.cStr(), len);
    s->allowFileUrls = _allowFileUrls;
    _shared = s;
    _tool = &tool;
    _listener = listener;
    s->thread = plat_thread_create("install", work, s, &err);
    if (!s->thread) {
        s->finished = true;   /* told as an installation that failed */
        s->error = err;
    }
    _timer = app_loop_add_timer(_loop, (uint64_t)POLL_MS * 1000000u, true, onTimer, this);
    return true;
}

void IDEToolInstall::cancel()
{
    if (_shared) {
        core_atomic_store_i32(&_shared->cancel, 1);
    }
}

IDEToolInstall::Phase IDEToolInstall::phase() const
{
    return _shared ? (Phase)core_atomic_load_i32(&_shared->phase) : DOWNLOADING;
}

uint64_t IDEToolInstall::done() const
{
    return _shared ? (uint64_t)core_atomic_load_i64(&_shared->done) : 0;
}

uint64_t IDEToolInstall::total() const
{
    return _shared ? (uint64_t)core_atomic_load_i64(&_shared->total) : 0;
}

void IDEToolInstall::onTimer(void *install)
{
    ((IDEToolInstall *)install)->poll();
}

void IDEToolInstall::poll()
{
    bool finished;
    CoreError error;
    IDEToolInstallListener *listener = _listener;
    plat_mutex_lock(_shared->mutex);
    finished = _shared->finished;
    error = _shared->error;
    plat_mutex_unlock(_shared->mutex);
    if (finished) {
        finish();
        if (listener) {
            listener->installFinished(*this, error);
        }
    }
}

void IDEToolInstall::finish()
{
    Shared *s = _shared;
    app_loop_cancel_timer(_loop, _timer);
    _timer = 0;
    if (s->thread) {
        plat_thread_join(s->thread);
    }
    plat_mutex_destroy(s->mutex);
    core_free(s->installDir);
    core_free(s);
    _shared = NULL;
}

/* ---- Uninstalling ----------------------------------------------------------------- */

static int depth(const char *path)
{
    int n = 0;
    for (; *path; path++) {
        n += *path == '/';
    }
    return n;
}

static int deepestFirst(const void *a, const void *b)
{
    return depth(*(const char *const *)b) - depth(*(const char *const *)a);
}

CoreStatus IDEToolInstall::uninstall(const char *installDir, const IDEToolInfo &tool,
                                     CoreError *err)
{
    CoreStrBuf dir, path;
    IDEToolManifest manifest;
    const char **dirs;
    CoreStatus status;
    int i;

    core_strbuf_init(&dir);
    core_strbuf_init(&path);
    core_strbuf_append_cstr(&dir, installDir);
    core_path_append(&dir, core_str_from_cstr(tool.id));
    status = manifest.read(dir.data, err);
    if (status == CORE_STATUS_NOT_FOUND) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "%s was not installed by RIDE51 in %s",
                       tool.name, dir.data);
    }
    if (status == CORE_STATUS_OK) {
        for (i = 0; i < manifest.files.count(); i++) {
            core_strbuf_clear(&path);
            core_strbuf_append_cstr(&path, dir.data);
            core_path_append(&path, core_str_from_cstr(manifest.files.at(i).cStr()));
            plat_file_remove(path.data, NULL);   /* already gone: fine */
        }
        dirs = (const char **)core_alloc(sizeof(char *) * (size_t)(manifest.dirs.count() + 1));
        for (i = 0; i < manifest.dirs.count(); i++) {
            dirs[i] = manifest.dirs.at(i).cStr();
        }
        qsort(dirs, (size_t)manifest.dirs.count(), sizeof *dirs, deepestFirst);
        for (i = 0; i < manifest.dirs.count(); i++) {
            core_strbuf_clear(&path);
            core_strbuf_append_cstr(&path, dir.data);
            core_path_append(&path, core_str_from_cstr(dirs[i]));
            plat_dir_remove(path.data, NULL);    /* kept if the user put files there */
        }
        core_free(dirs);
        core_strbuf_clear(&path);
        core_strbuf_append_cstr(&path, dir.data);
        core_path_append(&path, CORE_STR_LIT(IDE_TOOL_MANIFEST));
        status = plat_file_remove(path.data, err);
        if (status == CORE_STATUS_OK) {
            plat_dir_remove(dir.data, NULL);
        }
    }
    core_strbuf_fini(&dir);
    core_strbuf_fini(&path);
    return status;
}
