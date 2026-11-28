/*
 * Windows file system: the wide (UTF-16) Win32 calls, paths converted at
 * the boundary. Paths the system gives back use '/' (core/path's canonical
 * separator); Win32 accepts both. Files are opened sharing reading, writing
 * and deleting, as POSIX files always are. Paths longer than MAX_PATH work
 * only where Windows' long path support is enabled.
 */
#include "plat/fs.h"

#include "core/alloc.h"
#include "core/path.h"
#include "plat/win/win_internal.h"

#include <initguid.h>   /* the known folders' GUIDs, defined here */
#include <knownfolders.h>
#include <shlobj.h>
#include <string.h>

#define WIN_SHARE_ALL (FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE)

static bool is_not_found(DWORD code)
{
    return code == ERROR_FILE_NOT_FOUND || code == ERROR_PATH_NOT_FOUND;
}

/* GetFileAttributesW on a UTF-8 path; INVALID_FILE_ATTRIBUTES with the
 * thread's last error on failure. */
static DWORD attributes_of(const char *path)
{
    wchar_t *wide = win_wide(path);
    DWORD attributes = GetFileAttributesW(wide);
    DWORD code = GetLastError();
    core_free(wide);
    SetLastError(code);
    return attributes;
}

static bool is_directory(const char *path)
{
    DWORD a = attributes_of(path);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

static HANDLE open_handle(const char *path, DWORD access, DWORD disposition, DWORD flags)
{
    wchar_t *wide = win_wide(path);
    HANDLE h = CreateFileW(wide, access, WIN_SHARE_ALL, NULL, disposition, flags, NULL);
    DWORD code = GetLastError();
    core_free(wide);
    SetLastError(code);
    return h;
}

CoreStatus plat_file_info(const char *path, PlatFileInfo *out, CoreError *err)
{
    WIN32_FILE_ATTRIBUTE_DATA data;
    wchar_t *wide = win_wide(path);
    BOOL ok = GetFileAttributesExW(wide, GetFileExInfoStandard, &data);
    DWORD code = GetLastError();
    core_free(wide);
    if (!ok) {
        return win_error(err, code, "cannot stat", path);
    }
    out->is_dir = (data.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
    out->read_only = !out->is_dir && (data.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
    out->size = out->is_dir ? 0 : ((uint64_t)data.nFileSizeHigh << 32) | data.nFileSizeLow;
    out->mtime_ns = win_unix_ns_of(data.ftLastWriteTime);
    return CORE_STATUS_OK;
}

/* Reads until `size` bytes are read or the end; ReadFile takes a DWORD. */
static CoreStatus read_fully(HANDLE h, char *buf, size_t size, size_t *got, const char *path,
                             CoreError *err)
{
    size_t total = 0;
    while (total < size) {
        DWORD n = 0;
        DWORD want = (DWORD)CORE_MIN(size - total, (size_t)0x40000000u);
        if (!ReadFile(h, buf + total, want, &n, NULL)) {
            return win_last_error(err, "cannot read", path);
        }
        if (n == 0) {
            break;
        }
        total += n;
    }
    *got = total;
    return CORE_STATUS_OK;
}

static CoreStatus write_fully(HANDLE h, const char *buf, size_t size, const char *path,
                              CoreError *err)
{
    size_t total = 0;
    while (total < size) {
        DWORD n = 0;
        DWORD want = (DWORD)CORE_MIN(size - total, (size_t)0x40000000u);
        if (!WriteFile(h, buf + total, want, &n, NULL)) {
            return win_last_error(err, "cannot write", path);
        }
        total += n;
    }
    return CORE_STATUS_OK;
}

CoreStatus plat_file_read_all(const char *path, char **data, size_t *size, CoreError *err)
{
    LARGE_INTEGER length;
    CoreStatus status;
    size_t got = 0;
    char *buf;
    HANDLE h;

    *data = NULL;
    *size = 0;
    if (is_directory(path)) {
        return core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "cannot read '%s': is a directory",
                              path);
    }
    h = open_handle(path, GENERIC_READ, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL);
    if (h == INVALID_HANDLE_VALUE) {
        return win_last_error(err, "cannot open", path);
    }
    if (!GetFileSizeEx(h, &length)) {
        status = win_last_error(err, "cannot stat", path);
        CloseHandle(h);
        return status;
    }
    if ((uint64_t)length.QuadPart >= SIZE_MAX) {
        CloseHandle(h);
        return core_error_set(err, CORE_STATUS_LIMIT_EXCEEDED, "file too large: '%s'", path);
    }
    buf = (char *)core_try_alloc((size_t)length.QuadPart + 1);
    if (!buf) {
        CloseHandle(h);
        return core_error_set(err, CORE_STATUS_OUT_OF_MEMORY,
                              "not enough memory to read '%s' (%lld bytes)", path,
                              (long long)length.QuadPart);
    }
    status = read_fully(h, buf, (size_t)length.QuadPart, &got, path, err);
    CloseHandle(h);
    if (status != CORE_STATUS_OK) {
        core_free(buf);
        return status;
    }
    buf[got] = '\0';   /* the file may have shrunk since */
    *data = buf;
    *size = got;
    return CORE_STATUS_OK;
}

/* Deletes a file, also a read-only one (POSIX removes those: what counts is
 * the directory). */
static BOOL delete_file(const wchar_t *wide)
{
    DWORD attributes;
    if (DeleteFileW(wide)) {
        return TRUE;
    }
    if (GetLastError() != ERROR_ACCESS_DENIED) {
        return FALSE;
    }
    attributes = GetFileAttributesW(wide);
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_READONLY) == 0 ||
        !SetFileAttributesW(wide, attributes & ~(DWORD)FILE_ATTRIBUTE_READONLY)) {
        SetLastError(ERROR_ACCESS_DENIED);
        return FALSE;
    }
    return DeleteFileW(wide);
}

CoreStatus plat_file_write_atomic(const char *path, const void *data, size_t size, CoreError *err)
{
    static volatile LONG counter;
    CoreStrBuf tmp;
    CoreStatus status;
    wchar_t *wide_tmp, *wide_path;
    HANDLE h;

    /* The temporary file lives in the same directory, so the move is atomic. */
    core_strbuf_init(&tmp);
    core_strbuf_append_fmt(&tmp, "%s.tmp-%lu-%ld", path, (unsigned long)GetCurrentProcessId(),
                           (long)InterlockedIncrement(&counter));
    h = open_handle(tmp.data, GENERIC_WRITE, CREATE_NEW, FILE_ATTRIBUTE_NORMAL);
    if (h == INVALID_HANDLE_VALUE) {
        status = win_last_error(err, "cannot create temporary file for", path);
        core_strbuf_fini(&tmp);
        return status;
    }
    status = write_fully(h, (const char *)data, size, path, err);
    if (status == CORE_STATUS_OK && !FlushFileBuffers(h)) {
        status = win_last_error(err, "cannot flush", path);
    }
    if (!CloseHandle(h) && status == CORE_STATUS_OK) {
        status = win_last_error(err, "cannot close", path);
    }
    wide_tmp = win_wide(tmp.data);
    wide_path = win_wide(path);
    if (status == CORE_STATUS_OK &&
        !MoveFileExW(wide_tmp, wide_path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        status = win_last_error(err, "cannot replace", path);
    }
    if (status != CORE_STATUS_OK) {
        DeleteFileW(wide_tmp);
    }
    core_free(wide_tmp);
    core_free(wide_path);
    core_strbuf_fini(&tmp);
    return status;
}

CoreStatus plat_file_remove(const char *path, CoreError *err)
{
    wchar_t *wide = win_wide(path);
    BOOL ok = delete_file(wide);
    DWORD code = GetLastError();
    core_free(wide);
    return ok ? CORE_STATUS_OK : win_error(err, code, "cannot remove", path);
}

CoreStatus plat_file_set_executable(const char *path, CoreError *err)
{
    /* nothing to set: the name says it (.exe) */
    return attributes_of(path) != INVALID_FILE_ATTRIBUTES
               ? CORE_STATUS_OK
               : win_last_error(err, "cannot stat", path);
}

CoreStatus plat_file_rename(const char *from, const char *to, CoreError *err)
{
    wchar_t *wide_from = win_wide(from), *wide_to = win_wide(to);
    BOOL ok = MoveFileExW(wide_from, wide_to, MOVEFILE_REPLACE_EXISTING);
    DWORD code = GetLastError();
    core_free(wide_from);
    core_free(wide_to);
    return ok ? CORE_STATUS_OK : win_error(err, code, "cannot rename", from);
}

CoreStatus plat_file_set_read_only(const char *path, bool read_only, CoreError *err)
{
    DWORD a = attributes_of(path);
    wchar_t *wide;
    BOOL ok;
    DWORD code;
    if (a == INVALID_FILE_ATTRIBUTES) {
        return win_last_error(err, "cannot stat", path);
    }
    a = read_only ? a | FILE_ATTRIBUTE_READONLY : a & ~(DWORD)FILE_ATTRIBUTE_READONLY;
    wide = win_wide(path);
    ok = SetFileAttributesW(wide, a);
    code = GetLastError();
    core_free(wide);
    return ok ? CORE_STATUS_OK : win_error(err, code, "cannot change the mode of", path);
}

CoreStatus plat_file_set_mtime(const char *path, int64_t mtime_ns, CoreError *err)
{
    FILETIME ft = win_filetime_of(mtime_ns);
    HANDLE h = open_handle(path, FILE_WRITE_ATTRIBUTES, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
    CoreStatus status = CORE_STATUS_OK;
    if (h == INVALID_HANDLE_VALUE) {
        return win_last_error(err, "cannot set the time of", path);
    }
    if (!SetFileTime(h, NULL, NULL, &ft)) {
        status = win_last_error(err, "cannot set the time of", path);
    }
    CloseHandle(h);
    return status;
}

/* The final path of an open handle: links resolved, in our form. */
static CoreStatus final_path(HANDLE h, CoreStrBuf *out, const char *path, CoreError *err)
{
    wchar_t stack_buf[MAX_PATH + 8];
    wchar_t *buf = stack_buf;
    DWORD n = GetFinalPathNameByHandleW(h, stack_buf, (DWORD)CORE_ARRAY_COUNT(stack_buf),
                                        FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    if (n >= CORE_ARRAY_COUNT(stack_buf)) {
        buf = (wchar_t *)core_alloc((n + 1) * sizeof(wchar_t));
        n = GetFinalPathNameByHandleW(h, buf, n + 1, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS);
    }
    if (n == 0) {
        CoreStatus status = win_last_error(err, "cannot resolve", path);
        if (buf != stack_buf) {
            core_free(buf);
        }
        return status;
    }
    core_strbuf_clear(out);
    win_append_path(out, buf);
    if (buf != stack_buf) {
        core_free(buf);
    }
    return CORE_STATUS_OK;
}

CoreStatus plat_path_real(const char *path, CoreStrBuf *out, CoreError *err)
{
    HANDLE h = open_handle(path, 0, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS);
    CoreStatus status;
    if (h == INVALID_HANDLE_VALUE) {
        return win_last_error(err, "cannot resolve", path);
    }
    status = final_path(h, out, path, err);
    CloseHandle(h);
    return status;
}

/* ---- Open files --------------------------------------------------------- */

struct PlatFile {
    HANDLE handle;
};

/* CreateFile's disposition for the PLAT_FILE_CREATE, TRUNCATE and EXCLUSIVE bits. */
static DWORD disposition_of(unsigned flags)
{
    static const DWORD DISPOSITION[8] = {
        OPEN_EXISTING,      /* - */
        OPEN_ALWAYS,        /* CREATE */
        TRUNCATE_EXISTING,  /* TRUNCATE */
        CREATE_ALWAYS,      /* CREATE | TRUNCATE */
        OPEN_EXISTING,      /* EXCLUSIVE without CREATE: as POSIX, ignored */
        CREATE_NEW,         /* CREATE | EXCLUSIVE */
        TRUNCATE_EXISTING,
        CREATE_NEW,         /* CREATE | TRUNCATE | EXCLUSIVE: a new file is empty */
    };
    unsigned index = ((flags & PLAT_FILE_CREATE) ? 1u : 0u) |
                     ((flags & PLAT_FILE_TRUNCATE) ? 2u : 0u) |
                     ((flags & PLAT_FILE_EXCLUSIVE) ? 4u : 0u);
    return DISPOSITION[index];
}

CoreStatus plat_file_open(const char *path, unsigned flags, PlatFile **out, CoreError *err)
{
    static const DWORD ACCESS[4] = {
        GENERIC_READ, GENERIC_READ, GENERIC_WRITE, GENERIC_READ | GENERIC_WRITE
    };
    HANDLE h;
    *out = NULL;
    if (is_directory(path)) {
        return core_error_set(err, CORE_STATUS_ACCESS_DENIED, "cannot open '%s': a directory",
                              path);
    }
    h = open_handle(path, ACCESS[flags & (PLAT_FILE_READ | PLAT_FILE_WRITE)],
                    disposition_of(flags), FILE_ATTRIBUTE_NORMAL);
    if (h == INVALID_HANDLE_VALUE) {
        return win_last_error(err, "cannot open", path);
    }
    *out = CORE_NEW(PlatFile);
    (*out)->handle = h;
    return CORE_STATUS_OK;
}

void plat_file_close(PlatFile *file)
{
    if (file != NULL) {
        CloseHandle(file->handle);
        core_free(file);
    }
}

CoreStatus plat_file_read(PlatFile *file, void *data, size_t size, size_t *got, CoreError *err)
{
    return read_fully(file->handle, (char *)data, size, got, "file", err);
}

CoreStatus plat_file_write(PlatFile *file, const void *data, size_t size, CoreError *err)
{
    return write_fully(file->handle, (const char *)data, size, "file", err);
}

CoreStatus plat_file_seek(PlatFile *file, int64_t offset, PlatSeek from, uint64_t *position,
                          CoreError *err)
{
    static const DWORD METHOD[] = { FILE_BEGIN, FILE_CURRENT, FILE_END };
    LARGE_INTEGER distance, at;
    distance.QuadPart = offset;
    if (!SetFilePointerEx(file->handle, distance, &at, METHOD[from])) {
        return win_last_error(err, "cannot seek in", "file");
    }
    if (position != NULL) {
        *position = (uint64_t)at.QuadPart;
    }
    return CORE_STATUS_OK;
}

CoreStatus plat_file_truncate(PlatFile *file, uint64_t size, CoreError *err)
{
    FILE_END_OF_FILE_INFO end;   /* sets the size without moving the position */
    end.EndOfFile.QuadPart = (LONGLONG)size;
    return SetFileInformationByHandle(file->handle, FileEndOfFileInfo, &end, sizeof end)
               ? CORE_STATUS_OK
               : win_last_error(err, "cannot resize", "file");
}

CoreStatus plat_file_stat(PlatFile *file, PlatFileInfo *out, CoreError *err)
{
    BY_HANDLE_FILE_INFORMATION info;
    if (!GetFileInformationByHandle(file->handle, &info)) {
        return win_last_error(err, "cannot stat", "file");
    }
    out->is_dir = false;
    out->read_only = (info.dwFileAttributes & FILE_ATTRIBUTE_READONLY) != 0;
    out->size = ((uint64_t)info.nFileSizeHigh << 32) | info.nFileSizeLow;
    out->mtime_ns = win_unix_ns_of(info.ftLastWriteTime);
    return CORE_STATUS_OK;
}

CoreStatus plat_file_touch(PlatFile *file, int64_t mtime_ns, CoreError *err)
{
    FILETIME ft = win_filetime_of(mtime_ns);
    return SetFileTime(file->handle, NULL, NULL, &ft)
               ? CORE_STATUS_OK
               : win_last_error(err, "cannot set the time of", "file");
}

/* ---- Directories -------------------------------------------------------- */

CoreStatus plat_dir_create(const char *path, CoreError *err)
{
    wchar_t *wide = win_wide(path);
    BOOL ok = CreateDirectoryW(wide, NULL);
    DWORD code = GetLastError();
    core_free(wide);
    return ok ? CORE_STATUS_OK : win_error(err, code, "cannot create directory", path);
}

CoreStatus plat_dir_remove(const char *path, CoreError *err)
{
    wchar_t *wide = win_wide(path);
    BOOL ok = RemoveDirectoryW(wide);
    DWORD code = GetLastError();
    core_free(wide);
    return ok ? CORE_STATUS_OK : win_error(err, code, "cannot remove directory", path);
}

/* Length of the part of `path` no directory is created for: "C:/",
 * "//server/share/", "/", or nothing. */
static size_t root_length(const char *path)
{
    size_t i = 0, parts = 0;
    if (path[0] != '\0' && path[1] == ':') {
        return core_path_is_separator(path[2]) ? 3 : 2;
    }
    if (core_path_is_separator(path[0]) && core_path_is_separator(path[1])) {
        for (i = 2; path[i] != '\0' && parts < 2; i++) {
            parts += core_path_is_separator(path[i]);
        }
        return i;
    }
    return core_path_is_separator(path[0]) ? 1 : 0;
}

CoreStatus plat_dir_create_all(const char *path, CoreError *err)
{
    CoreStrBuf partial;
    CoreStatus status = CORE_STATUS_OK;
    size_t i, len = strlen(path);

    /* Create each prefix ending at a separator, then the full path. */
    core_strbuf_init(&partial);
    core_strbuf_append(&partial, path, len);
    for (i = root_length(path) + 1; i <= len && status == CORE_STATUS_OK; i++) {
        if (i < len && !core_path_is_separator(partial.data[i])) {
            continue;
        }
        partial.data[i] = '\0';
        if (!is_directory(partial.data)) {
            status = plat_dir_create(partial.data, err);
        }
        if (i < len) {
            partial.data[i] = path[i];
        }
    }
    core_strbuf_fini(&partial);
    if (status == CORE_STATUS_ALREADY_EXISTS) {
        return core_error_set(err, CORE_STATUS_ALREADY_EXISTS,
                              "cannot create directory '%s': a file with that name exists", path);
    }
    return status;
}

/* Calls `fn` for each entry of `path` with its find data; stops when it
 * returns false. An empty listing (a drive's root) is not an error. */
typedef bool (*EntryFn)(const WIN32_FIND_DATAW *entry, void *user);

static CoreStatus for_each_entry(const char *path, EntryFn fn, void *user, CoreError *err)
{
    WIN32_FIND_DATAW entry;
    CoreStrBuf pattern;
    wchar_t *wide;
    HANDLE find;
    DWORD code;

    core_strbuf_init(&pattern);
    core_strbuf_append_cstr(&pattern, path);
    core_path_append(&pattern, CORE_STR_LIT("*"));
    wide = win_wide(pattern.data);
    core_strbuf_fini(&pattern);
    find = FindFirstFileExW(wide, FindExInfoBasic, &entry, FindExSearchNameMatch, NULL,
                            FIND_FIRST_EX_LARGE_FETCH);
    code = GetLastError();
    core_free(wide);
    if (find == INVALID_HANDLE_VALUE) {
        if (code == ERROR_FILE_NOT_FOUND && is_directory(path)) {
            return CORE_STATUS_OK;
        }
        return win_error(err, code, "cannot open directory", path);
    }
    do {
        if (wcscmp(entry.cFileName, L".") == 0 || wcscmp(entry.cFileName, L"..") == 0) {
            continue;
        }
        if (!fn(&entry, user)) {
            FindClose(find);
            return CORE_STATUS_OK;
        }
    } while (FindNextFileW(find, &entry));
    code = GetLastError();
    FindClose(find);
    return code == ERROR_NO_MORE_FILES ? CORE_STATUS_OK
                                       : win_error(err, code, "cannot read directory", path);
}

typedef struct ListContext {
    PlatDirEntryFn fn;
    void          *user;
    CoreStrBuf     name;
} ListContext;

static bool list_entry(const WIN32_FIND_DATAW *entry, void *user)
{
    ListContext *c = (ListContext *)user;
    core_strbuf_clear(&c->name);
    win_append_utf8(&c->name, entry->cFileName);
    return c->fn(c->name.data, (entry->dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0, c->user);
}

CoreStatus plat_dir_list(const char *path, PlatDirEntryFn fn, void *user, CoreError *err)
{
    ListContext c;
    CoreStatus status;
    c.fn = fn;
    c.user = user;
    core_strbuf_init(&c.name);
    status = for_each_entry(path, list_entry, &c, err);
    core_strbuf_fini(&c.name);
    return status;
}

typedef struct RemoveContext {
    const char *path;
    CoreError  *err;
    CoreStatus  status;
} RemoveContext;

static bool remove_entry(const WIN32_FIND_DATAW *entry, void *user)
{
    RemoveContext *c = (RemoveContext *)user;
    CoreStrBuf child;
    core_strbuf_init(&child);
    core_strbuf_append_cstr(&child, c->path);
    core_strbuf_append_char(&child, '/');
    win_append_utf8(&child, entry->cFileName);
    c->status = plat_dir_remove_tree(child.data, c->err);
    core_strbuf_fini(&child);
    return c->status == CORE_STATUS_OK;
}

CoreStatus plat_dir_remove_tree(const char *path, CoreError *err)
{
    DWORD a = attributes_of(path);
    RemoveContext c;
    CoreStatus status;

    if (a == INVALID_FILE_ATTRIBUTES) {
        DWORD code = GetLastError();
        return is_not_found(code) ? CORE_STATUS_OK : win_error(err, code, "cannot stat", path);
    }
    if ((a & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return plat_file_remove(path, err);
    }
    if ((a & FILE_ATTRIBUTE_REPARSE_POINT) == 0) {   /* a link (junction): itself only */
        c.path = path;
        c.err = err;
        c.status = CORE_STATUS_OK;
        status = for_each_entry(path, remove_entry, &c, err);
        if (status != CORE_STATUS_OK) {
            return status;
        }
        if (c.status != CORE_STATUS_OK) {
            return c.status;
        }
    }
    return plat_dir_remove(path, err);
}

/* ---- Where things are ---------------------------------------------------- */

CoreStatus plat_program_path(CoreStrBuf *out, CoreError *err)
{
    HANDLE h;
    CoreStatus status;
    wchar_t *buf = NULL;
    DWORD size = MAX_PATH, n;

    core_strbuf_clear(out);
    do {   /* the buffer grows until the name fits */
        core_free(buf);
        size *= 2;
        buf = (wchar_t *)core_alloc(size * sizeof(wchar_t));
        n = GetModuleFileNameW(NULL, buf, size);
    } while (n == size);
    if (n == 0) {
        core_free(buf);
        return win_last_error(err, "cannot read the executable path", "");
    }
    /* with links resolved, as POSIX's /proc/self/exe */
    h = CreateFileW(buf, 0, WIN_SHARE_ALL, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS, NULL);
    if (h != INVALID_HANDLE_VALUE) {
        status = final_path(h, out, "the executable", err);
        CloseHandle(h);
    } else {
        win_append_path(out, buf);
        status = CORE_STATUS_OK;
    }
    core_free(buf);
    return status;
}

CoreStatus plat_current_dir(CoreStrBuf *out, CoreError *err)
{
    DWORD n = GetCurrentDirectoryW(0, NULL);
    wchar_t *buf;
    core_strbuf_clear(out);
    if (n == 0) {
        return win_last_error(err, "cannot read the current directory", ".");
    }
    buf = (wchar_t *)core_alloc(n * sizeof(wchar_t));
    if (GetCurrentDirectoryW(n, buf) == 0) {
        CoreStatus status = win_last_error(err, "cannot read the current directory", ".");
        core_free(buf);
        return status;
    }
    win_append_path(out, buf);
    core_free(buf);
    return CORE_STATUS_OK;
}

CoreStatus plat_user_dir(PlatUserDir which, CoreStrBuf *out, CoreError *err)
{
    static const KNOWNFOLDERID *const FOLDERS[PLAT_USER_DIR_COUNT] = {
        &FOLDERID_Profile, &FOLDERID_Desktop, &FOLDERID_Documents, &FOLDERID_Downloads,
    };
    CoreStrBuf home;
    PWSTR wide = NULL;
    bool found;

    core_strbuf_clear(out);
    found = SUCCEEDED(SHGetKnownFolderPath(FOLDERS[which], KF_FLAG_DONT_VERIFY, NULL, &wide));
    if (found) {
        win_append_path(out, wide);
        core_path_normalize(out);
    }
    CoTaskMemFree(wide);
    /* As on POSIX, a folder set to the home itself counts as none. */
    if (found && which != PLAT_USER_DIR_HOME) {
        core_strbuf_init(&home);
        found = plat_user_dir(PLAT_USER_DIR_HOME, &home, NULL) != CORE_STATUS_OK ||
                !core_str_eq(core_strbuf_view(out), core_strbuf_view(&home));
        core_strbuf_fini(&home);
    }
    found = found && is_directory(core_strbuf_cstr(out));
    if (!found) {
        core_strbuf_clear(out);
        return core_error_set(err, CORE_STATUS_NOT_FOUND, "the user has no such directory");
    }
    return CORE_STATUS_OK;
}

void plat_font_dirs(PlatRootFn fn, void *user)
{
    static const KNOWNFOLDERID *const FOLDERS[] = { &FOLDERID_LocalAppData, &FOLDERID_Fonts };
    static const char *const SUBDIRS[] = { "Microsoft/Windows/Fonts", NULL };
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(FOLDERS); i++) {
        PWSTR wide = NULL;
        if (SUCCEEDED(SHGetKnownFolderPath(FOLDERS[i], KF_FLAG_DONT_VERIFY, NULL, &wide))) {
            CoreStrBuf dir;
            core_strbuf_init(&dir);
            win_append_path(&dir, wide);
            if (SUBDIRS[i]) {
                core_path_append(&dir, core_str_from_cstr(SUBDIRS[i]));
            }
            core_path_normalize(&dir);
            fn(core_strbuf_cstr(&dir), user);
            core_strbuf_fini(&dir);
        }
        CoTaskMemFree(wide);
    }
}

void plat_roots(PlatRootFn fn, void *user)
{
    DWORD drives = GetLogicalDrives();
    char path[4] = "A:/";
    int i;
    for (i = 0; i < 26; i++) {
        if (drives & (1u << i)) {
            path[0] = (char)('A' + i);
            fn(path, user);
        }
    }
}
