/*
 * core/log.h - Leveled logging with pluggable sinks.
 *
 * Messages carry a level, a module tag ("plat", "json", "zx"…) and the
 * source location. Sinks receive formatted records. Without any registered
 * sink, records go to stderr. Records below the minimum level are discarded
 * before formatting.
 *
 * Thread-safety: core_log may be called from any thread. Sinks are called with
 * an internal lock held, so they must be quick and must not log themselves.
 * Register and unregister sinks only while a single thread is running
 * (startup/shutdown).
 */
#ifndef CORE_LOG_H
#define CORE_LOG_H

#include "core/defs.h"

#include <stdarg.h>

CORE_EXTERN_C_BEGIN

#define CORE_LOG_LEVEL_LIST(X) \
    X(DEBUG, "D")              \
    X(INFO,  "I")              \
    X(WARN,  "W")              \
    X(ERROR, "E")

typedef enum CoreLogLevel {
#define CORE_LOG_LEVEL_ENUM(name, tag) CORE_LOG_##name,
    CORE_LOG_LEVEL_LIST(CORE_LOG_LEVEL_ENUM)
#undef CORE_LOG_LEVEL_ENUM
    CORE_LOG_LEVEL_COUNT
} CoreLogLevel;

typedef struct CoreLogRecord {
    CoreLogLevel level;
    const char  *module;
    const char  *file;
    int          line;
    const char  *message;   /* NUL-terminated; valid only during the sink call */
} CoreLogRecord;

typedef void (*CoreLogSinkFn)(const CoreLogRecord *record, void *user);

#define CORE_LOG_MAX_SINKS 4

/* Returns false if all sink slots are in use. */
bool core_log_add_sink(CoreLogSinkFn fn, void *user);
void core_log_remove_sink(CoreLogSinkFn fn, void *user);

void         core_log_set_min_level(CoreLogLevel level);
CoreLogLevel core_log_min_level(void);

/* Single-letter tag of a level ("D", "I", "W", "E"). */
const char *core_log_level_tag(CoreLogLevel level);

void core_log_write(CoreLogLevel level, const char *module, const char *file, int line,
                    const char *fmt, ...) CORE_PRINTF_FMT(5, 6);
void core_log_vwrite(CoreLogLevel level, const char *module, const char *file, int line,
                     const char *fmt, va_list args);

#define core_log_debug(module, ...) \
    core_log_write(CORE_LOG_DEBUG, (module), __FILE__, __LINE__, __VA_ARGS__)
#define core_log_info(module, ...) \
    core_log_write(CORE_LOG_INFO, (module), __FILE__, __LINE__, __VA_ARGS__)
#define core_log_warn(module, ...) \
    core_log_write(CORE_LOG_WARN, (module), __FILE__, __LINE__, __VA_ARGS__)
#define core_log_error(module, ...) \
    core_log_write(CORE_LOG_ERROR, (module), __FILE__, __LINE__, __VA_ARGS__)

CORE_EXTERN_C_END

#endif /* CORE_LOG_H */
