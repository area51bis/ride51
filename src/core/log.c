#include "core/log.h"

#include "core/atomic.h"

#include <stdio.h>

typedef struct LogSink {
    CoreLogSinkFn fn;
    void      *user;
} LogSink;

static const char *const g_level_tags[CORE_LOG_LEVEL_COUNT] = {
#define CORE_LOG_LEVEL_TAG(name, tag) tag,
    CORE_LOG_LEVEL_LIST(CORE_LOG_LEVEL_TAG)
#undef CORE_LOG_LEVEL_TAG
};

static CoreSpinLock  g_lock;
static LogSink       g_sinks[CORE_LOG_MAX_SINKS];
static size_t        g_sink_count;
#if defined(CORE_DEBUG)
static CoreAtomicI32 g_min_level = { CORE_LOG_DEBUG };
#else
static CoreAtomicI32 g_min_level = { CORE_LOG_INFO };
#endif

static void stderr_sink(const CoreLogRecord *record, void *user)
{
    CORE_UNUSED(user);
    fprintf(stderr, "[%s] %s: %s\n", core_log_level_tag(record->level), record->module,
            record->message);
}

bool core_log_add_sink(CoreLogSinkFn fn, void *user)
{
    if (g_sink_count == CORE_LOG_MAX_SINKS) {
        return false;
    }
    g_sinks[g_sink_count].fn = fn;
    g_sinks[g_sink_count].user = user;
    g_sink_count++;
    return true;
}

void core_log_remove_sink(CoreLogSinkFn fn, void *user)
{
    size_t i;
    for (i = 0; i < g_sink_count; i++) {
        if (g_sinks[i].fn == fn && g_sinks[i].user == user) {
            g_sinks[i] = g_sinks[--g_sink_count];
            return;
        }
    }
}

void core_log_set_min_level(CoreLogLevel level)
{
    core_atomic_store_i32(&g_min_level, (int32_t)level);
}

CoreLogLevel core_log_min_level(void)
{
    return (CoreLogLevel)core_atomic_load_i32(&g_min_level);
}

const char *core_log_level_tag(CoreLogLevel level)
{
    return (unsigned)level < CORE_LOG_LEVEL_COUNT ? g_level_tags[level] : "?";
}

void core_log_vwrite(CoreLogLevel level, const char *module, const char *file, int line,
                     const char *fmt, va_list args)
{
    char message[2048];
    CoreLogRecord record;
    size_t i;

    if ((int32_t)level < core_atomic_load_i32(&g_min_level)) {
        return;
    }
    vsnprintf(message, sizeof message, fmt, args);   /* long messages are truncated */

    record.level = level;
    record.module = module;
    record.file = file;
    record.line = line;
    record.message = message;

    core_spin_lock(&g_lock);
    if (g_sink_count == 0) {
        stderr_sink(&record, NULL);
    }
    for (i = 0; i < g_sink_count; i++) {
        g_sinks[i].fn(&record, g_sinks[i].user);
    }
    core_spin_unlock(&g_lock);
}

void core_log_write(CoreLogLevel level, const char *module, const char *file, int line,
                    const char *fmt, ...)
{
    va_list args;
    va_start(args, fmt);
    core_log_vwrite(level, module, file, line, fmt, args);
    va_end(args);
}
