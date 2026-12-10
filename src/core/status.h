/*
 * core/status.h - Status codes and error reporting for fallible operations.
 *
 * Convention (12 §4): fallible functions return CoreStatus (or NULL) and take an
 * optional `CoreError *err` as their last parameter. When `err` is non-NULL and
 * the call fails, it receives the code, a readable message and the source
 * location that raised it. Errors are never swallowed: a caller either
 * handles the error or propagates it.
 *
 * Thread-safety: CoreError is a plain value; each thread uses its own.
 */
#ifndef CORE_STATUS_H
#define CORE_STATUS_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

/* X-macro list: one place defines both the enum and the names table. */
#define CORE_STATUS_LIST(X)                                \
    X(OK,              "ok")                               \
    X(INVALID_ARGUMENT,"invalid argument")                 \
    X(OUT_OF_MEMORY,   "out of memory")                    \
    X(NOT_FOUND,       "not found")                        \
    X(ALREADY_EXISTS,  "already exists")                   \
    X(ACCESS_DENIED,   "access denied")                    \
    X(IO_ERROR,        "I/O error")                        \
    X(PARSE_ERROR,     "parse error")                      \
    X(UNSUPPORTED,     "unsupported")                      \
    X(LIMIT_EXCEEDED,  "limit exceeded")                   \
    X(CANCELLED,       "cancelled")                        \
    X(TIMEOUT,         "timeout")                          \
    X(PLATFORM_ERROR,  "platform error")                   \
    X(INTERNAL,        "internal error")

typedef enum CoreStatus {
#define CORE_STATUS_ENUM(name, text) CORE_STATUS_##name,
    CORE_STATUS_LIST(CORE_STATUS_ENUM)
#undef CORE_STATUS_ENUM
    CORE_STATUS_COUNT
} CoreStatus;

#define CORE_ERROR_MESSAGE_MAX 512

typedef struct CoreError {
    CoreStatus  code;
    const char *file;     /* source location that raised the error */
    int         line;
    char        message[CORE_ERROR_MESSAGE_MAX];
} CoreError;

/* Human-readable name of a status code. */
const char *core_status_name(CoreStatus status);

/* Fills `err` (if non-NULL) and returns `code`, so callers can write
 * `return core_error_set(err, CORE_STATUS_IO_ERROR, "cannot read %s", path);`. The arguments
 * may include err->message itself (a message wrapped in more words). */
CoreStatus core_error_set_at(CoreError *err, CoreStatus code, const char *file, int line,
                             const char *fmt, ...) CORE_PRINTF_FMT(5, 6);

#define core_error_set(err, code, ...) \
    core_error_set_at((err), (code), __FILE__, __LINE__, __VA_ARGS__)

/* Resets `err` to CORE_STATUS_OK with an empty message. */
void core_error_clear(CoreError *err);

CORE_EXTERN_C_END

#endif /* CORE_STATUS_H */
