/*
 * plat/win/win_internal.h - What the Windows backend's files share: the
 * Win32 headers, errors mapped to CoreStatus, and text converted between
 * UTF-8 (ours) and UTF-16 (Win32's). Internal to src/plat/win.
 */
#ifndef PLAT_WIN_WIN_INTERNAL_H
#define PLAT_WIN_WIN_INTERNAL_H

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif
#ifndef UNICODE
#  define UNICODE
#endif
#include <windows.h>

#include "core/status.h"
#include "core/str.h"

/* Maps a Win32 error code (GetLastError) to a CoreStatus and fills `err` with
 * "<what> '<subject>': <the system's reason>". */
CoreStatus win_error_at(CoreError *err, DWORD code, const char *what, const char *subject,
                        const char *file, int line);

#define win_error(err, code, what, subject) \
    win_error_at((err), (code), (what), (subject), __FILE__, __LINE__)

/* The same for the last error of this thread. */
#define win_last_error(err, what, subject) win_error((err), GetLastError(), (what), (subject))

/* UTF-8 to a new NUL-terminated UTF-16 string (free with core_free). */
wchar_t *win_wide(const char *utf8);

/* Appends NUL-terminated UTF-16 to `out` as UTF-8. */
void win_append_utf8(CoreStrBuf *out, const wchar_t *wide);

/* Appends a path from Win32 to `out` in our form: UTF-8, '/' separators,
 * without the "\\?\" prefix GetFinalPathNameByHandle gives. */
void win_append_path(CoreStrBuf *out, const wchar_t *wide);

/* Makes the system's timer tick every millisecond (timeBeginPeriod), once
 * for the life of the process: by default waits with a timeout (messages,
 * condition variables) end on a 15.6 ms tick, too coarse for a timer of a
 * few milliseconds or a 50 Hz frame. Called before every such wait. */
void win_fine_timers(void);

/* FILETIME (100 ns since 1601) to and from ns since the Unix epoch. */
int64_t  win_unix_ns_of(FILETIME ft);
FILETIME win_filetime_of(int64_t unix_ns);

#endif /* PLAT_WIN_WIN_INTERNAL_H */
