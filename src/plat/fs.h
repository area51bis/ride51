/*
 * plat/fs.h - File system services.
 *
 * Paths are UTF-8 (converted to the OS encoding at the boundary). Errors are
 * mapped to CoreStatus codes: CORE_STATUS_NOT_FOUND, CORE_STATUS_ACCESS_DENIED,
 * CORE_STATUS_ALREADY_EXISTS, CORE_STATUS_IO_ERROR, and so on. The message includes
 * the path and the OS reason.
 *
 * Writes that replace a file are atomic (temporary file + flush + rename),
 * so a crash never leaves a half-written configuration or project file.
 *
 * Thread-safety: all functions may be called from any thread.
 */
#ifndef PLAT_FS_H
#define PLAT_FS_H

#include "core/status.h"
#include "core/str.h"

CORE_EXTERN_C_BEGIN

typedef struct PlatFileInfo {
    bool     is_dir;
    bool     read_only;      /* the owner may not write it */
    uint64_t size;           /* bytes; 0 for directories */
    int64_t  mtime_ns;       /* modification time, ns since the Unix epoch */
} PlatFileInfo;

/* CORE_STATUS_NOT_FOUND if the path does not exist. */
CoreStatus plat_file_info(const char *path, PlatFileInfo *out, CoreError *err);

/* Reads a whole file. *data is NUL-terminated (not counted in *size) and must
 * be freed with core_free. Uses core_try_alloc: huge files fail cleanly. */
CoreStatus plat_file_read_all(const char *path, char **data, size_t *size, CoreError *err);

/* Atomically creates or replaces `path` with `size` bytes from `data`. */
CoreStatus plat_file_write_atomic(const char *path, const void *data, size_t size, CoreError *err);

CoreStatus plat_file_remove(const char *path, CoreError *err);
/* Lets the file run as a program (the programs of a tool installed by
 * the IDE). Nothing to do on Windows, where the name says it. */
CoreStatus plat_file_set_executable(const char *path, CoreError *err);
CoreStatus plat_file_rename(const char *from, const char *to, CoreError *err);

/* Makes the file read-only for everyone, or writable again by its owner. */
CoreStatus plat_file_set_read_only(const char *path, bool read_only, CoreError *err);

/* Sets the modification time (ns since the Unix epoch). */
CoreStatus plat_file_set_mtime(const char *path, int64_t mtime_ns, CoreError *err);

/* The absolute path of `path` with every symbolic link, "." and ".."
 * resolved (sandboxes check where a path really leads with it). */
CoreStatus plat_path_real(const char *path, CoreStrBuf *out, CoreError *err);

/* ---- Open files ---------------------------------------------------------
 * For programs that read and write parts of a file (the DOS emulator's
 * file handles). Unbuffered: each call is one system call. */

typedef struct PlatFile PlatFile;

enum {
    PLAT_FILE_READ      = 0x01,
    PLAT_FILE_WRITE     = 0x02,
    PLAT_FILE_CREATE    = 0x04,   /* create it if missing */
    PLAT_FILE_TRUNCATE  = 0x08,   /* empty it */
    PLAT_FILE_EXCLUSIVE = 0x10    /* with CREATE: fail if it exists */
};

typedef enum PlatSeek { PLAT_SEEK_SET, PLAT_SEEK_CUR, PLAT_SEEK_END } PlatSeek;

/* Opens a file (never a directory) with PLAT_FILE_* flags. */
CoreStatus plat_file_open(const char *path, unsigned flags, PlatFile **out, CoreError *err);
void       plat_file_close(PlatFile *file);

/* Reads up to `size` bytes at the file's position; fewer only at the end. */
CoreStatus plat_file_read(PlatFile *file, void *data, size_t size, size_t *got, CoreError *err);
CoreStatus plat_file_write(PlatFile *file, const void *data, size_t size, CoreError *err);

/* Moves the position; *position (may be NULL) gets the new one. */
CoreStatus plat_file_seek(PlatFile *file, int64_t offset, PlatSeek from, uint64_t *position,
                          CoreError *err);

/* Cuts or extends the file to `size` bytes (the position stays). */
CoreStatus plat_file_truncate(PlatFile *file, uint64_t size, CoreError *err);

CoreStatus plat_file_stat(PlatFile *file, PlatFileInfo *out, CoreError *err);

/* Sets the modification time of an open file (ns since the Unix epoch). */
CoreStatus plat_file_touch(PlatFile *file, int64_t mtime_ns, CoreError *err);

/* Creates one directory; CORE_STATUS_ALREADY_EXISTS if something has its name. */
CoreStatus plat_dir_create(const char *path, CoreError *err);

/* Creates `path` and any missing parents. Succeeds if it already exists. */
CoreStatus plat_dir_create_all(const char *path, CoreError *err);

/* Removes an empty directory. */
CoreStatus plat_dir_remove(const char *path, CoreError *err);

/* Removes `path` and everything below it. Links are removed, never
 * followed: what one points to stays. A path that does not exist is not
 * an error. On failure part of the tree may be gone. */
CoreStatus plat_dir_remove_tree(const char *path, CoreError *err);

/* Calls `fn` for each entry of `path` (excluding "." and ".."), in no
 * particular order. Returning false from `fn` stops the listing early. */
typedef bool (*PlatDirEntryFn)(const char *name, bool is_dir, void *user);
CoreStatus plat_dir_list(const char *path, PlatDirEntryFn fn, void *user, CoreError *err);

/* Absolute path of the running executable, with symbolic links resolved.
 * Everything a program stores lives under its directory (D-029), so this is
 * the only location the platform layer provides: there are no per-user
 * directories (XDG, %APPDATA%) and no system temp directory.
 *   Linux:   /proc/self/exe
 *   macOS:   _NSGetExecutablePath, then realpath
 *   Windows: GetModuleFileNameW */
CoreStatus plat_program_path(CoreStrBuf *out, CoreError *err);

/* Absolute path of the directory the program was started from (the
 * process's working directory). Only for navigation: file choosers start
 * there and relative paths of the command line are read from it; nothing
 * is stored there (D-029).
 *   Linux:   getcwd
 *   Windows: GetCurrentDirectoryW */
CoreStatus plat_current_dir(CoreStrBuf *out, CoreError *err);

/* Well-known directories of the user, offered by file choosers as places
 * to go. They are only for navigation: programs never store anything
 * there (D-029). */
#define PLAT_USER_DIR_LIST(X) \
    X(HOME)                   \
    X(DESKTOP)                \
    X(DOCUMENTS)              \
    X(DOWNLOADS)

typedef enum PlatUserDir {
#define PLAT_USER_DIR_ENUM(name) PLAT_USER_DIR_##name,
    PLAT_USER_DIR_LIST(PLAT_USER_DIR_ENUM)
#undef PLAT_USER_DIR_ENUM
    PLAT_USER_DIR_COUNT
} PlatUserDir;

/* Absolute path of `which`; CORE_STATUS_NOT_FOUND when the user has none
 * (or it does not exist).
 *   Linux:   $HOME (or the password database); the others from
 *            $XDG_CONFIG_HOME/user-dirs.dirs (default ~/.config), so
 *            localized names ("Descargas") work, else ~/Desktop,
 *            ~/Documents, ~/Downloads. A directory set to $HOME itself
 *            counts as none.
 *   Windows: the known folders (SHGetKnownFolderPath) */
CoreStatus plat_user_dir(PlatUserDir which, CoreStrBuf *out, CoreError *err);

/* Calls `fn` with each root of the file systems, for file choosers to
 * offer, in order. Only for navigation, as plat_user_dir.
 *   POSIX:   "/"
 *   Windows: each drive with a letter ("C:/", "D:/"), whether or not it
 *            holds a disc now */
typedef void (*PlatRootFn)(const char *path, void *user);
void plat_roots(PlatRootFn fn, void *user);

/* Calls `fn` with each directory where the system and the user install
 * fonts, whether or not it exists, in order. Only for reading them (D-029:
 * nothing is ever written there); they are searched with their subdirectories.
 *   POSIX:   $XDG_DATA_HOME/fonts (default ~/.local/share/fonts), ~/.fonts,
 *            then <dir>/fonts of each of $XDG_DATA_DIRS (default
 *            /usr/local/share and /usr/share)
 *   Windows: %LOCALAPPDATA%\Microsoft\Windows\Fonts (fonts installed for the
 *            user), then the system's Fonts folder */
void plat_font_dirs(PlatRootFn fn, void *user);

CORE_EXTERN_C_END

#endif /* PLAT_FS_H */
