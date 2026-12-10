#include "core/status.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static const char *const g_status_names[CORE_STATUS_COUNT] = {
#define CORE_STATUS_NAME(name, text) text,
    CORE_STATUS_LIST(CORE_STATUS_NAME)
#undef CORE_STATUS_NAME
};

const char *core_status_name(CoreStatus status)
{
    if ((unsigned)status >= CORE_STATUS_COUNT) {
        return "unknown status";
    }
    return g_status_names[status];
}

CoreStatus core_error_set_at(CoreError *err, CoreStatus code, const char *file, int line,
                             const char *fmt, ...)
{
    va_list args;
    char message[CORE_ERROR_MESSAGE_MAX]; /* the arguments may be err->message itself */

    if (!err) {
        return code;
    }
    err->code = code;
    err->file = file;
    err->line = line;
    va_start(args, fmt);
    vsnprintf(message, sizeof message, fmt, args);
    va_end(args);
    memcpy(err->message, message, sizeof message);
    return code;
}

void core_error_clear(CoreError *err)
{
    if (err) {
        err->code = CORE_STATUS_OK;
        err->file = NULL;
        err->line = 0;
        err->message[0] = '\0';
    }
}
