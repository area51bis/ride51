#include "core/assert.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

static void default_panic_handler(const char *file, int line, const char *message)
{
    fprintf(stderr, "PANIC %s:%d: %s\n", file, line, message);
    fflush(stderr);
}

static CorePanicHandler g_panic_handler = default_panic_handler;

void core_panic_set_handler(CorePanicHandler handler)
{
    g_panic_handler = handler ? handler : default_panic_handler;
}

void core_panic_at(const char *file, int line, const char *fmt, ...)
{
    char message[1024];
    va_list args;

    va_start(args, fmt);
    vsnprintf(message, sizeof message, fmt, args);
    va_end(args);

    g_panic_handler(file, line, message);
    abort();
}
