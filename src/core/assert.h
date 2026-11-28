/*
 * core/assert.h - Assertions and fatal errors.
 *
 * CORE_ASSERT  checks internal invariants in debug builds only.
 * CORE_VERIFY  checks invariants in every build.
 * core_panic   reports an unrecoverable programming error and aborts.
 *
 * User and I/O errors never panic; they are reported through CoreError
 * (core/status.h). The panic handler can be replaced (e.g. by the platform
 * layer, to show a message box) and must not return.
 *
 * Thread-safety: core_panic may be called from any thread. Set the handler once
 * at startup, before other threads exist.
 */
#ifndef CORE_ASSERT_H
#define CORE_ASSERT_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef void (*CorePanicHandler)(const char *file, int line, const char *message);

/* Replaces the panic handler. NULL restores the default (stderr + abort). */
void core_panic_set_handler(CorePanicHandler handler);

CORE_NORETURN void core_panic_at(const char *file, int line, const char *fmt, ...)
    CORE_PRINTF_FMT(3, 4);

#define core_panic(...) core_panic_at(__FILE__, __LINE__, __VA_ARGS__)

#define CORE_VERIFY(cond)                                           \
    do {                                                            \
        if (CORE_UNLIKELY(!(cond))) {                               \
            core_panic_at(__FILE__, __LINE__, "verify failed: %s", #cond); \
        }                                                        \
    } while (0)

#if defined(CORE_DEBUG)
#  define CORE_ASSERT(cond)                                         \
    do {                                                            \
        if (CORE_UNLIKELY(!(cond))) {                               \
            core_panic_at(__FILE__, __LINE__, "assert failed: %s", #cond); \
        }                                                        \
    } while (0)
#else
/* sizeof keeps the expression type-checked and its variables "used",
 * without evaluating it. */
#  define CORE_ASSERT(cond) ((void)sizeof((cond) ? 1 : 0))
#endif

CORE_EXTERN_C_END

#endif /* CORE_ASSERT_H */
