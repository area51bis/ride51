#include "plat/win/win_internal.h"

#include "core/alloc.h"

#include <string.h>

/* Win32 errors with a status of their own; the rest are I/O errors. */
static const struct {
    DWORD      code;
    CoreStatus status;
} WIN_STATUS[] = {
    { ERROR_FILE_NOT_FOUND, CORE_STATUS_NOT_FOUND },
    { ERROR_PATH_NOT_FOUND, CORE_STATUS_NOT_FOUND },
    { ERROR_INVALID_DRIVE, CORE_STATUS_NOT_FOUND },
    { ERROR_BAD_NETPATH, CORE_STATUS_NOT_FOUND },
    { ERROR_BAD_NET_NAME, CORE_STATUS_NOT_FOUND },
    { ERROR_DIRECTORY, CORE_STATUS_NOT_FOUND },
    { ERROR_MOD_NOT_FOUND, CORE_STATUS_NOT_FOUND },
    { ERROR_ACCESS_DENIED, CORE_STATUS_ACCESS_DENIED },
    { ERROR_SHARING_VIOLATION, CORE_STATUS_ACCESS_DENIED },
    { ERROR_LOCK_VIOLATION, CORE_STATUS_ACCESS_DENIED },
    { ERROR_WRITE_PROTECT, CORE_STATUS_ACCESS_DENIED },
    { ERROR_PRIVILEGE_NOT_HELD, CORE_STATUS_ACCESS_DENIED },
    { ERROR_FILE_EXISTS, CORE_STATUS_ALREADY_EXISTS },
    { ERROR_ALREADY_EXISTS, CORE_STATUS_ALREADY_EXISTS },
    { ERROR_DIR_NOT_EMPTY, CORE_STATUS_ALREADY_EXISTS },
    { ERROR_NOT_ENOUGH_MEMORY, CORE_STATUS_OUT_OF_MEMORY },
    { ERROR_OUTOFMEMORY, CORE_STATUS_OUT_OF_MEMORY },
    { ERROR_INVALID_PARAMETER, CORE_STATUS_INVALID_ARGUMENT },
    { ERROR_INVALID_NAME, CORE_STATUS_INVALID_ARGUMENT },
    { ERROR_FILENAME_EXCED_RANGE, CORE_STATUS_INVALID_ARGUMENT },
    { ERROR_BAD_EXE_FORMAT, CORE_STATUS_INVALID_ARGUMENT },
    { ERROR_DISK_FULL, CORE_STATUS_LIMIT_EXCEEDED },
    { ERROR_HANDLE_DISK_FULL, CORE_STATUS_LIMIT_EXCEEDED },
    { ERROR_TOO_MANY_OPEN_FILES, CORE_STATUS_LIMIT_EXCEEDED },
    { ERROR_FILE_TOO_LARGE, CORE_STATUS_LIMIT_EXCEEDED },
    { ERROR_TIMEOUT, CORE_STATUS_TIMEOUT },
    { WAIT_TIMEOUT, CORE_STATUS_TIMEOUT },
    { ERROR_NOT_SUPPORTED, CORE_STATUS_UNSUPPORTED },
    { ERROR_CALL_NOT_IMPLEMENTED, CORE_STATUS_UNSUPPORTED },
};

static CoreStatus status_of(DWORD code)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(WIN_STATUS); i++) {
        if (WIN_STATUS[i].code == code) {
            return WIN_STATUS[i].status;
        }
    }
    return CORE_STATUS_IO_ERROR;
}

CoreStatus win_error_at(CoreError *err, DWORD code, const char *what, const char *subject,
                        const char *file, int line)
{
    wchar_t reason[160];
    CoreStrBuf text;
    CoreStatus status = status_of(code);
    DWORD n;

    if (err == NULL) {
        return status;
    }
    n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code,
                       MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), reason,
                       (DWORD)CORE_ARRAY_COUNT(reason), NULL);
    if (n == 0) {   /* no English text installed: the user's language */
        n = FormatMessageW(FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, NULL, code,
                           0, reason, (DWORD)CORE_ARRAY_COUNT(reason), NULL);
    }
    while (n > 0 && (reason[n - 1] == L'\r' || reason[n - 1] == L'\n' || reason[n - 1] == L'.')) {
        n--;   /* the system's text ends in ".\r\n" */
    }
    reason[n] = L'\0';
    core_strbuf_init(&text);
    win_append_utf8(&text, reason);
    core_error_set_at(err, status, file, line, "%s '%s': %s (error %lu)", what,
                      subject ? subject : "", core_strbuf_cstr(&text), (unsigned long)code);
    core_strbuf_fini(&text);
    return status;
}

wchar_t *win_wide(const char *utf8)
{
    CORE_STATIC_ASSERT(sizeof(wchar_t) == sizeof(uint16_t), wchar_is_utf16);
    return (wchar_t *)core_utf8_to_utf16(utf8, strlen(utf8), NULL);
}

void win_append_utf8(CoreStrBuf *out, const wchar_t *wide)
{
    size_t len = 0;
    char *utf8 = core_utf16_to_utf8((const uint16_t *)wide, &len);
    core_strbuf_append(out, utf8, len);
    core_free(utf8);
}

void win_append_path(CoreStrBuf *out, const wchar_t *wide)
{
    size_t start = out->len, i;
    if (wcsncmp(wide, L"\\\\?\\UNC\\", 8) == 0) {
        core_strbuf_append_cstr(out, "//");
        wide += 8;
    } else if (wcsncmp(wide, L"\\\\?\\", 4) == 0) {
        wide += 4;
    }
    win_append_utf8(out, wide);
    for (i = start; i < out->len; i++) {
        if (out->data[i] == '\\') {
            out->data[i] = '/';
        }
    }
}

/* 100 ns intervals between 1601-01-01 and 1970-01-01 */
#define WIN_EPOCH_DELTA 116444736000000000LL

int64_t win_unix_ns_of(FILETIME ft)
{
    int64_t t = (int64_t)(((uint64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime);
    return (t - WIN_EPOCH_DELTA) * 100;
}

FILETIME win_filetime_of(int64_t unix_ns)
{
    FILETIME ft;
    int64_t units = unix_ns / 100;
    uint64_t t;
    if (unix_ns % 100 < 0) {
        units--;   /* floor */
    }
    t = (uint64_t)(units + WIN_EPOCH_DELTA);
    ft.dwLowDateTime = (DWORD)t;
    ft.dwHighDateTime = (DWORD)(t >> 32);
    return ft;
}
