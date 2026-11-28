/*
 * core/alloc.h - General-purpose heap allocation.
 *
 * All heap memory in the project goes through these functions (02 §6).
 *
 * Policy (12 §5):
 *   core_alloc / core_alloc_zero / core_realloc panic on out-of-memory.
 *   core_try_alloc returns NULL instead; use it for large, user-driven sizes.
 *   A size of 0 is valid and returns a unique pointer that must be freed.
 *   core_free(NULL) is a no-op.
 *
 * Debug builds (CORE_DEBUG) track every block with its source location, detect
 * buffer overruns (guard bytes checked on free), fill new memory with 0xCD
 * and freed memory with 0xDD, and can report leaks. Release builds call the C
 * runtime directly, with no overhead.
 *
 * Thread-safety: every function may be called from any thread.
 */
#ifndef CORE_ALLOC_H
#define CORE_ALLOC_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

void *core_alloc_at(size_t size, const char *file, int line);
void *core_alloc_zero_at(size_t size, const char *file, int line);
void *core_realloc_at(void *ptr, size_t size, const char *file, int line);
void *core_try_alloc_at(size_t size, const char *file, int line);
void  core_free(void *ptr);

#define core_alloc(size)          core_alloc_at((size), __FILE__, __LINE__)
#define core_alloc_zero(size)     core_alloc_zero_at((size), __FILE__, __LINE__)
#define core_realloc(ptr, size)   core_realloc_at((ptr), (size), __FILE__, __LINE__)
#define core_try_alloc(size)      core_try_alloc_at((size), __FILE__, __LINE__)

/* Typed helpers. The count * size product is overflow-checked. */
void *core_alloc_array_at(size_t count, size_t elem_size, bool zero, const char *file, int line);
#define CORE_NEW(type)            ((type *)core_alloc_zero(sizeof(type)))
#define CORE_NEW_ARRAY(type, n) \
    ((type *)core_alloc_array_at((n), sizeof(type), true, __FILE__, __LINE__))

/* Debug-build statistics. In release builds `tracking` is false and every
 * counter is zero. */
typedef struct CoreAllocStats {
    bool   tracking;
    size_t live_blocks;
    size_t live_bytes;
    size_t peak_bytes;
    size_t total_blocks;   /* blocks allocated since start */
} CoreAllocStats;

void core_alloc_get_stats(CoreAllocStats *out);

/* Calls `report` for every live block (debug builds only) and returns the
 * number of live blocks. Typically called at shutdown to detect leaks. */
typedef void (*CoreLeakReportFn)(const char *file, int line, size_t size, void *user);
size_t core_alloc_report_leaks(CoreLeakReportFn report, void *user);

CORE_EXTERN_C_END

#endif /* CORE_ALLOC_H */
