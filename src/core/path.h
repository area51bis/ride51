/*
 * core/path.h - Path string manipulation (no file system access).
 *
 * Paths are UTF-8. '/' is the canonical separator. On Windows, '\\' is also
 * accepted as a separator on input. These functions only manipulate strings;
 * file system queries belong to plat/fs.h.
 *
 * Thread-safety: none needed (pure functions).
 */
#ifndef CORE_PATH_H
#define CORE_PATH_H

#include "core/str.h"

CORE_EXTERN_C_BEGIN

/* What separates the directories of a search list (PATH, INCLUDE). */
#if defined(CORE_OS_WINDOWS)
#  define CORE_PATH_LIST_SEPARATOR ';'
#else
#  define CORE_PATH_LIST_SEPARATOR ':'
#endif

bool core_path_is_separator(char c);

/* Appends `component` to `out` with exactly one separator between them.
 * An absolute `component` replaces the contents of `out`. */
void core_path_append(CoreStrBuf *out, CoreStr component);

/* Last component ("dir/file.txt" -> "file.txt"); trailing separators ignored. */
CoreStr core_path_filename(CoreStr path);

/* Everything before the last component ("dir/file.txt" -> "dir"); "" if none.
 * The root is preserved ("/file" -> "/"). */
CoreStr core_path_parent(CoreStr path);

/* Extension of the filename without the dot ("a/b.tar.gz" -> "gz"); "" if
 * none. A leading dot does not start an extension (".profile" -> ""). */
CoreStr core_path_extension(CoreStr path);

/* True for "/x" and, on Windows, "C:/x", "C:\\x" and "\\\\server\\share". */
bool core_path_is_absolute(CoreStr path);

/* `path` resolved against directory `base`: an absolute `path` as it is, a relative one under
 * `base`; normalized (core_path_normalize). Replaces the contents of `out`. */
void core_path_resolve(CoreStrBuf *out, CoreStr base, CoreStr path);

/* `path` relative to directory `base` when it is under it ("/p/src/a.c" in "/p": "src/a.c"),
 * otherwise `path` itself (also with an empty `base`). Both normalized; a view into `path`. */
CoreStr core_path_inside(CoreStr path, CoreStr base);

/* Rewrites `path` in canonical form: separators become '/', repeated ones
 * collapse, "." components go and "name/.." pairs cancel. A ".." at the
 * start of a relative path stays; above the root it is dropped. There is
 * no trailing separator except for a root ("/", and "C:/" on Windows).
 * A relative path that cancels out becomes ".". */
void core_path_normalize(CoreStrBuf *path);

/* Whether `name` matches the wildcard `pattern`: '*' matches any run of
 * characters (also none), '?' exactly one (a UTF-8 code point); other
 * characters match themselves, ignoring ASCII case with `fold_case`. */
bool core_path_match(CoreStr pattern, CoreStr name, bool fold_case);

CORE_EXTERN_C_END

#endif /* CORE_PATH_H */
