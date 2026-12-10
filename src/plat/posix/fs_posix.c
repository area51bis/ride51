#define _POSIX_C_SOURCE 200809L
#define _XOPEN_SOURCE 700   /* realpath */
#define _DARWIN_C_SOURCE    /* macOS: st_mtimespec */

#include "plat/fs.h"

#include "core/alloc.h"
#include "core/path.h"
#include "plat/posix/posix_error.h"

#include <dirent.h>
#include <pwd.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#if defined(__APPLE__)
#  include <mach-o/dyld.h>   /* _NSGetExecutablePath */
#endif

/* The modification time in nanoseconds since the epoch (macOS names the field otherwise). */
static int64_t mtime_ns(const struct stat *st)
{
#if defined(__APPLE__)
    return (int64_t)st->st_mtimespec.tv_sec * 1000000000 + st->st_mtimespec.tv_nsec;
#else
    return (int64_t)st->st_mtim.tv_sec * 1000000000 + st->st_mtim.tv_nsec;
#endif
}

CoreStatus plat_file_info(const char *path, PlatFileInfo *out, CoreError *err)
{
    struct stat st;

    if (stat(path, &st) != 0) {
        return posix_error(err, errno, "cannot stat", path);
    }
    out->is_dir = S_ISDIR(st.st_mode);
    out->read_only = (st.st_mode & S_IWUSR) == 0;
    out->size = out->is_dir ? 0 : (uint64_t)st.st_size;
    out->mtime_ns = mtime_ns(&st);
    return CORE_STATUS_OK;
}

/* Reads until `size` bytes are read or EOF; retries on EINTR. */
static CoreStatus read_fully(int fd, char *buf, size_t size, size_t *got, const char *path,
                             CoreError *err)
{
    size_t total = 0;
    while (total < size) {
        ssize_t n = read(fd, buf + total, size - total);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return posix_error(err, errno, "cannot read", path);
        }
        if (n == 0) {
            break;
        }
        total += (size_t)n;
    }
    *got = total;
    return CORE_STATUS_OK;
}

CoreStatus plat_file_read_all(const char *path, char **data, size_t *size, CoreError *err)
{
    struct stat st;
    CoreStatus status;
    size_t got = 0;
    char *buf;
    int fd;

    *data = NULL;
    *size = 0;
    fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        return posix_error(err, errno, "cannot open", path);
    }
    if (fstat(fd, &st) != 0) {
        status = posix_error(err, errno, "cannot stat", path);
        close(fd);
        return status;
    }
    if (S_ISDIR(st.st_mode)) {
        close(fd);
        return core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "cannot read '%s': is a directory",
                              path);
    }
    if ((uint64_t)st.st_size >= SIZE_MAX) {
        close(fd);
        return core_error_set(err, CORE_STATUS_LIMIT_EXCEEDED, "file too large: '%s'", path);
    }
    buf = (char *)core_try_alloc((size_t)st.st_size + 1);
    if (!buf) {
        close(fd);
        return core_error_set(err, CORE_STATUS_OUT_OF_MEMORY,
                              "not enough memory to read '%s' (%lld bytes)", path,
                              (long long)st.st_size);
    }
    status = read_fully(fd, buf, (size_t)st.st_size, &got, path, err);
    close(fd);
    if (status != CORE_STATUS_OK) {
        core_free(buf);
        return status;
    }
    buf[got] = '\0';   /* the file may have shrunk since fstat */
    *data = buf;
    *size = got;
    return CORE_STATUS_OK;
}

static CoreStatus write_fully(int fd, const char *buf, size_t size, const char *path,
                              CoreError *err)
{
    size_t total = 0;
    while (total < size) {
        ssize_t n = write(fd, buf + total, size - total);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return posix_error(err, errno, "cannot write", path);
        }
        total += (size_t)n;
    }
    return CORE_STATUS_OK;
}

CoreStatus plat_file_write_atomic(const char *path, const void *data, size_t size, CoreError *err)
{
    CoreStrBuf tmp;
    CoreStatus status;
    int fd;

    /* The temporary file lives in the same directory, so rename() is atomic. */
    core_strbuf_init(&tmp);
    core_strbuf_append_fmt(&tmp, "%s.tmp-XXXXXX", path);
    fd = mkstemp(tmp.data);
    if (fd < 0) {
        status = posix_error(err, errno, "cannot create temporary file for", path);
        core_strbuf_fini(&tmp);
        return status;
    }
    status = write_fully(fd, (const char *)data, size, path, err);
    if (status == CORE_STATUS_OK && fsync(fd) != 0) {
        status = posix_error(err, errno, "cannot flush", path);
    }
    if (close(fd) != 0 && status == CORE_STATUS_OK) {
        status = posix_error(err, errno, "cannot close", path);
    }
    if (status == CORE_STATUS_OK && rename(tmp.data, path) != 0) {
        status = posix_error(err, errno, "cannot replace", path);
    }
    if (status != CORE_STATUS_OK) {
        unlink(tmp.data);
    }
    core_strbuf_fini(&tmp);
    return status;
}

CoreStatus plat_file_remove(const char *path, CoreError *err)
{
    return unlink(path) == 0 ? CORE_STATUS_OK : posix_error(err, errno, "cannot remove", path);
}

CoreStatus plat_file_set_executable(const char *path, CoreError *err)
{
    struct stat st;
    if (stat(path, &st) != 0) {
        return posix_error(err, errno, "cannot stat", path);
    }
    /* execute for whoever may read it */
    if (chmod(path, st.st_mode | ((st.st_mode & 0444) >> 2)) != 0) {
        return posix_error(err, errno, "cannot make executable", path);
    }
    return CORE_STATUS_OK;
}

CoreStatus plat_file_rename(const char *from, const char *to, CoreError *err)
{
    return rename(from, to) == 0 ? CORE_STATUS_OK : posix_error(err, errno, "cannot rename", from);
}

CoreStatus plat_file_set_read_only(const char *path, bool read_only, CoreError *err)
{
    struct stat st;
    mode_t mode;
    if (stat(path, &st) != 0) {
        return posix_error(err, errno, "cannot stat", path);
    }
    mode = read_only ? st.st_mode & ~(mode_t)0222 : st.st_mode | S_IWUSR;
    return chmod(path, mode) == 0 ? CORE_STATUS_OK
                                  : posix_error(err, errno, "cannot change the mode of", path);
}

static struct timespec timespec_of(int64_t ns)
{
    struct timespec t;
    int64_t sec = ns / 1000000000;
    int64_t rem = ns % 1000000000;
    if (rem < 0) {
        rem += 1000000000;
        sec--;
    }
    t.tv_sec = (time_t)sec;
    t.tv_nsec = (long)rem;
    return t;
}

CoreStatus plat_file_set_mtime(const char *path, int64_t mtime_ns, CoreError *err)
{
    struct timespec times[2];
    times[0].tv_sec = 0;
    times[0].tv_nsec = UTIME_OMIT;   /* access time unchanged */
    times[1] = timespec_of(mtime_ns);
    return utimensat(AT_FDCWD, path, times, 0) == 0
               ? CORE_STATUS_OK
               : posix_error(err, errno, "cannot set the time of", path);
}

CoreStatus plat_path_real(const char *path, CoreStrBuf *out, CoreError *err)
{
    char *real = realpath(path, NULL);
    if (real == NULL) {
        return posix_error(err, errno, "cannot resolve", path);
    }
    core_strbuf_clear(out);
    core_strbuf_append_cstr(out, real);
    free(real);
    return CORE_STATUS_OK;
}

/* ---- Open files --------------------------------------------------------- */

struct PlatFile {
    int fd;
};

CoreStatus plat_file_open(const char *path, unsigned flags, PlatFile **out, CoreError *err)
{
    int mode = O_CLOEXEC;
    int fd;
    struct stat st;
    *out = NULL;
    switch (flags & (PLAT_FILE_READ | PLAT_FILE_WRITE)) {
    case PLAT_FILE_WRITE: mode |= O_WRONLY; break;
    case PLAT_FILE_READ | PLAT_FILE_WRITE: mode |= O_RDWR; break;
    default: mode |= O_RDONLY; break;
    }
    mode |= (flags & PLAT_FILE_CREATE) ? O_CREAT : 0;
    mode |= (flags & PLAT_FILE_TRUNCATE) ? O_TRUNC : 0;
    mode |= (flags & PLAT_FILE_EXCLUSIVE) ? O_EXCL : 0;
    fd = open(path, mode, 0666);
    if (fd < 0) {
        return posix_error(err, errno, "cannot open", path);
    }
    if (fstat(fd, &st) != 0 || S_ISDIR(st.st_mode)) {
        close(fd);
        return core_error_set(err, CORE_STATUS_ACCESS_DENIED, "cannot open '%s': a directory",
                              path);
    }
    *out = CORE_NEW(PlatFile);
    (*out)->fd = fd;
    return CORE_STATUS_OK;
}

void plat_file_close(PlatFile *file)
{
    if (file != NULL) {
        close(file->fd);
        core_free(file);
    }
}

CoreStatus plat_file_read(PlatFile *file, void *data, size_t size, size_t *got, CoreError *err)
{
    return read_fully(file->fd, (char *)data, size, got, "file", err);
}

CoreStatus plat_file_write(PlatFile *file, const void *data, size_t size, CoreError *err)
{
    return write_fully(file->fd, (const char *)data, size, "file", err);
}

CoreStatus plat_file_seek(PlatFile *file, int64_t offset, PlatSeek from, uint64_t *position,
                          CoreError *err)
{
    static const int WHENCE[] = { SEEK_SET, SEEK_CUR, SEEK_END };
    off_t at = lseek(file->fd, (off_t)offset, WHENCE[from]);
    if (at < 0) {
        return posix_error(err, errno, "cannot seek in", "file");
    }
    if (position != NULL) {
        *position = (uint64_t)at;
    }
    return CORE_STATUS_OK;
}

CoreStatus plat_file_truncate(PlatFile *file, uint64_t size, CoreError *err)
{
    return ftruncate(file->fd, (off_t)size) == 0 ? CORE_STATUS_OK
                                                 : posix_error(err, errno, "cannot resize", "file");
}

CoreStatus plat_file_stat(PlatFile *file, PlatFileInfo *out, CoreError *err)
{
    struct stat st;
    if (fstat(file->fd, &st) != 0) {
        return posix_error(err, errno, "cannot stat", "file");
    }
    out->is_dir = false;
    out->read_only = (st.st_mode & S_IWUSR) == 0;
    out->size = (uint64_t)st.st_size;
    out->mtime_ns = mtime_ns(&st);
    return CORE_STATUS_OK;
}

CoreStatus plat_file_touch(PlatFile *file, int64_t mtime_ns, CoreError *err)
{
    struct timespec times[2];
    times[0].tv_sec = 0;
    times[0].tv_nsec = UTIME_OMIT;
    times[1] = timespec_of(mtime_ns);
    return futimens(file->fd, times) == 0 ? CORE_STATUS_OK
                                          : posix_error(err, errno, "cannot set the time of",
                                                        "file");
}

CoreStatus plat_dir_create(const char *path, CoreError *err)
{
    return mkdir(path, 0777) == 0 ? CORE_STATUS_OK
                                  : posix_error(err, errno, "cannot create directory", path);
}

CoreStatus plat_dir_remove(const char *path, CoreError *err)
{
    return rmdir(path) == 0 ? CORE_STATUS_OK
                            : posix_error(err, errno, "cannot remove directory", path);
}

CoreStatus plat_dir_remove_tree(const char *path, CoreError *err)
{
    struct stat st;
    DIR *dir;
    struct dirent *entry;
    CoreStrBuf child;
    CoreStatus status = CORE_STATUS_OK;

    if (lstat(path, &st) != 0) {
        return errno == ENOENT ? CORE_STATUS_OK : posix_error(err, errno, "cannot stat", path);
    }
    if (!S_ISDIR(st.st_mode)) {
        /* a file or a link (to a directory too): itself only */
        return unlink(path) == 0 ? CORE_STATUS_OK
                                 : posix_error(err, errno, "cannot remove", path);
    }
    dir = opendir(path);
    if (!dir) {
        return posix_error(err, errno, "cannot open directory", path);
    }
    core_strbuf_init(&child);
    while (status == CORE_STATUS_OK && (entry = readdir(dir)) != NULL) {
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        core_strbuf_clear(&child);
        core_strbuf_append_cstr(&child, path);
        core_path_append(&child, core_str_from_cstr(entry->d_name));
        status = plat_dir_remove_tree(child.data, err);
    }
    closedir(dir);
    core_strbuf_fini(&child);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    return rmdir(path) == 0 ? CORE_STATUS_OK
                            : posix_error(err, errno, "cannot remove directory", path);
}

CoreStatus plat_dir_create_all(const char *path, CoreError *err)
{
    CoreStrBuf partial;
    CoreStatus status = CORE_STATUS_OK;
    size_t i, len = strlen(path);

    /* Create each prefix ending at a separator, then the full path. */
    core_strbuf_init(&partial);
    core_strbuf_append(&partial, path, len);
    for (i = 1; i <= len && status == CORE_STATUS_OK; i++) {
        if (i < len && !core_path_is_separator(partial.data[i])) {
            continue;
        }
        partial.data[i] = '\0';
        if (mkdir(partial.data, 0777) != 0 && errno != EEXIST) {
            status = posix_error(err, errno, "cannot create directory", partial.data);
        }
        if (i < len) {
            partial.data[i] = path[i];
        }
    }
    if (status == CORE_STATUS_OK) {
        struct stat st;
        if (stat(path, &st) != 0 || !S_ISDIR(st.st_mode)) {
            status = core_error_set(err, CORE_STATUS_ALREADY_EXISTS,
                                    "cannot create directory '%s': a file with that name exists",
                                    path);
        }
    }
    core_strbuf_fini(&partial);
    return status;
}

CoreStatus plat_dir_list(const char *path, PlatDirEntryFn fn, void *user, CoreError *err)
{
    DIR *dir = opendir(path);
    struct dirent *entry;
    CoreStrBuf full;

    if (!dir) {
        return posix_error(err, errno, "cannot open directory", path);
    }
    core_strbuf_init(&full);
    for (;;) {
        bool is_dir;
        struct stat st;

        errno = 0;
        entry = readdir(dir);
        if (!entry) {
            break;
        }
        if (strcmp(entry->d_name, ".") == 0 || strcmp(entry->d_name, "..") == 0) {
            continue;
        }
        /* d_type is not in POSIX; stat gives the type portably (following symlinks). */
        core_strbuf_clear(&full);
        core_strbuf_append_cstr(&full, path);
        core_path_append(&full, core_str_from_cstr(entry->d_name));
        is_dir = stat(full.data, &st) == 0 && S_ISDIR(st.st_mode);
        if (!fn(entry->d_name, is_dir, user)) {
            break;
        }
    }
    core_strbuf_fini(&full);
    if (entry == NULL && errno != 0) {
        int saved = errno;
        closedir(dir);
        return posix_error(err, saved, "cannot read directory", path);
    }
    closedir(dir);
    return CORE_STATUS_OK;
}

#if defined(__APPLE__)
CoreStatus plat_program_path(CoreStrBuf *out, CoreError *err)
{
    char     path[4096];
    uint32_t size = sizeof path;

    core_strbuf_clear(out);
    if (_NSGetExecutablePath(path, &size) != 0) {
        return core_error_set(err, CORE_STATUS_LIMIT_EXCEEDED,
                              "the executable path is longer than %d bytes", (int)sizeof path - 1);
    }
    return plat_path_real(path, out, err);   /* the links resolved, as /proc/self/exe's */
}
#else
CoreStatus plat_program_path(CoreStrBuf *out, CoreError *err)
{
    char    buf[4096];
    ssize_t n = readlink("/proc/self/exe", buf, sizeof buf);

    core_strbuf_clear(out);
    if (n < 0) {
        return posix_error(err, errno, "cannot read the executable path", "/proc/self/exe");
    }
    if ((size_t)n >= sizeof buf) {
        return core_error_set(err, CORE_STATUS_LIMIT_EXCEEDED,
                              "the executable path is longer than %d bytes", (int)sizeof buf - 1);
    }
    core_strbuf_append(out, buf, (size_t)n);
    return CORE_STATUS_OK;
}
#endif

CoreStatus plat_current_dir(CoreStrBuf *out, CoreError *err)
{
    char buf[4096];
    core_strbuf_clear(out);
    if (!getcwd(buf, sizeof buf)) {
        return posix_error(err, errno, "cannot read the current directory", ".");
    }
    core_strbuf_append_cstr(out, buf);
    return CORE_STATUS_OK;
}

/* ---- User directories ---------------------------------------------------- */

static bool is_directory(const char *path)
{
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool home_dir(CoreStrBuf *out)
{
    const char *home = getenv("HOME");
    if (!home || !home[0]) {
        struct passwd *pw = getpwuid(getuid());
        home = pw ? pw->pw_dir : NULL;
    }
    if (!home || !home[0]) {
        return false;
    }
    core_strbuf_clear(out);
    core_strbuf_append_cstr(out, home);
    core_path_normalize(out);
    return true;
}

/* The value of XDG_<key>_DIR in user-dirs.dirs ("$HOME/x" or "/abs"), or
 * false. Lines look like: XDG_DOWNLOAD_DIR="$HOME/Descargas" */
static bool xdg_user_dir(const char *key, const char *home, CoreStrBuf *out)
{
    CoreStrBuf file, name;
    const char *config = getenv("XDG_CONFIG_HOME");
    char *data = NULL, *line;
    size_t size;
    bool found = false;

    core_strbuf_init(&file);
    core_strbuf_init(&name);
    if (config && config[0] == '/') {
        core_strbuf_append_cstr(&file, config);
    } else {
        core_strbuf_append_cstr(&file, home);
        core_path_append(&file, CORE_STR_LIT(".config"));
    }
    core_path_append(&file, CORE_STR_LIT("user-dirs.dirs"));
    core_strbuf_append_fmt(&name, "XDG_%s_DIR=\"", key);
    if (plat_file_read_all(core_strbuf_cstr(&file), &data, &size, NULL) == CORE_STATUS_OK) {
        for (line = data; line && *line && !found; line = strchr(line, '\n')) {
            const char *value, *end;
            if (*line == '\n') {
                line++;
            }
            while (*line == ' ' || *line == '\t') {
                line++;
            }
            if (strncmp(line, core_strbuf_cstr(&name), name.len) != 0) {
                continue;
            }
            value = line + name.len;
            end = strchr(value, '"');
            if (!end) {
                break;
            }
            core_strbuf_clear(out);
            if (strncmp(value, "$HOME", 5) == 0) {
                core_strbuf_append_cstr(out, home);
                value += 5;
            }
            core_strbuf_append(out, value, (size_t)(end - value));
            core_path_normalize(out);
            found = true;
        }
        core_free(data);
    }
    core_strbuf_fini(&file);
    core_strbuf_fini(&name);
    return found;
}

CoreStatus plat_user_dir(PlatUserDir which, CoreStrBuf *out, CoreError *err)
{
    static const struct {
        const char *xdg;        /* XDG_<key>_DIR */
        const char *fallback;   /* under $HOME */
    } DIRS[PLAT_USER_DIR_COUNT] = {
        { NULL, NULL }, { "DESKTOP", "Desktop" }, { "DOCUMENTS", "Documents" },
        { "DOWNLOAD", "Downloads" },
    };
    CoreStrBuf home;
    bool found;

    core_strbuf_init(&home);
    found = home_dir(&home);
    if (found && which == PLAT_USER_DIR_HOME) {
        core_strbuf_clear(out);
        core_strbuf_append(out, home.data, home.len);
    } else if (found) {
        if (!xdg_user_dir(DIRS[which].xdg, core_strbuf_cstr(&home), out)) {
            core_strbuf_clear(out);
            core_strbuf_append(out, home.data, home.len);
            core_path_append(out, core_str_from_cstr(DIRS[which].fallback));
        }
        found = !core_str_eq(core_strbuf_view(out), core_strbuf_view(&home));
    }
    found = found && is_directory(core_strbuf_cstr(out));
    core_strbuf_fini(&home);
    if (!found) {
        core_strbuf_clear(out);
        return core_error_set(err, CORE_STATUS_NOT_FOUND, "the user has no such directory");
    }
    return CORE_STATUS_OK;
}

void plat_roots(PlatRootFn fn, void *user)
{
    fn("/", user);
}

/* Calls `fn` with "<base>/<sub>" (base as is: an absolute path). */
static void font_dir(const char *base, size_t len, const char *sub, PlatRootFn fn, void *user)
{
    CoreStrBuf dir;
    core_strbuf_init(&dir);
    core_strbuf_append(&dir, base, len);
    core_path_append(&dir, core_str_from_cstr(sub));
    core_path_normalize(&dir);
    fn(core_strbuf_cstr(&dir), user);
    core_strbuf_fini(&dir);
}

void plat_font_dirs(PlatRootFn fn, void *user)
{
    const char *data_home = getenv("XDG_DATA_HOME");
    const char *data_dirs = getenv("XDG_DATA_DIRS");
    CoreStrBuf home;

    core_strbuf_init(&home);
    if (home_dir(&home)) {
        if (data_home && data_home[0] == '/') {
            font_dir(data_home, strlen(data_home), "fonts", fn, user);
        } else {
            font_dir(home.data, home.len, ".local/share/fonts", fn, user);
        }
        font_dir(home.data, home.len, ".fonts", fn, user);
    }
    core_strbuf_fini(&home);
    if (!data_dirs || !data_dirs[0]) {
        data_dirs = "/usr/local/share:/usr/share";
    }
    while (*data_dirs) {
        const char *end = strchr(data_dirs, ':');
        size_t len = end ? (size_t)(end - data_dirs) : strlen(data_dirs);
        if (len > 0 && data_dirs[0] == '/') {
            font_dir(data_dirs, len, "fonts", fn, user);
        }
        data_dirs += len + (end ? 1 : 0);
    }
}
