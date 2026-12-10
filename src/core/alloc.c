#include "core/alloc.h"

#include "core/assert.h"
#include "core/atomic.h"

#include <stdlib.h>
#include <string.h>

void *core_alloc_array_at(size_t count, size_t elem_size, bool zero, const char *file, int line)
{
    if (elem_size != 0 && count > SIZE_MAX / elem_size) {
        core_panic_at(file, line, "allocation size overflow (%zu x %zu)", count, elem_size);
    }
    return zero ? core_alloc_zero_at(count * elem_size, file, line)
                : core_alloc_at(count * elem_size, file, line);
}

#if defined(CORE_DEBUG)

/* ---- Debug implementation: tracked blocks with guards ------------------ */

#define BLOCK_MAGIC      0x52414C4Cu   /* "RALL" */
#define FREED_MAGIC      0x46524545u   /* "FREE" */
#define GUARD_SIZE       16
#define GUARD_BYTE       0xFD
#define FILL_NEW_BYTE    0xCD
#define FILL_FREED_BYTE  0xDD

typedef struct BlockHeader BlockHeader;
struct BlockHeader {
    BlockHeader *prev;
    BlockHeader *next;
    const char  *file;
    size_t       size;
    int          line;
    uint32_t     magic;
};

/* The header is padded so user memory keeps the maximum alignment. */
#define HEADER_SIZE CORE_ALIGN_UP(sizeof(BlockHeader), CORE_MAX_ALIGN)

static CoreSpinLock   g_lock;
static BlockHeader   *g_blocks;
static CoreAllocStats g_stats = { true, 0, 0, 0, 0 };

static void *user_ptr(BlockHeader *h) { return (unsigned char *)h + HEADER_SIZE; }
static BlockHeader *header_of(void *p)
{
    return (BlockHeader *)(void *)((unsigned char *)p - HEADER_SIZE);
}

static bool guard_intact(const BlockHeader *h)
{
    const unsigned char *guard = (const unsigned char *)h + HEADER_SIZE + h->size;
    size_t i;
    for (i = 0; i < GUARD_SIZE; i++) {
        if (guard[i] != GUARD_BYTE) {
            return false;
        }
    }
    return true;
}

static void link_block(BlockHeader *h)
{
    core_spin_lock(&g_lock);
    h->prev = NULL;
    h->next = g_blocks;
    if (g_blocks) {
        g_blocks->prev = h;
    }
    g_blocks = h;
    g_stats.live_blocks++;
    g_stats.total_blocks++;
    g_stats.live_bytes += h->size;
    if (g_stats.live_bytes > g_stats.peak_bytes) {
        g_stats.peak_bytes = g_stats.live_bytes;
    }
    core_spin_unlock(&g_lock);
}

static void unlink_block(BlockHeader *h)
{
    core_spin_lock(&g_lock);
    if (h->prev) {
        h->prev->next = h->next;
    } else {
        g_blocks = h->next;
    }
    if (h->next) {
        h->next->prev = h->prev;
    }
    g_stats.live_blocks--;
    g_stats.live_bytes -= h->size;
    core_spin_unlock(&g_lock);
}

static void *tracked_alloc(size_t size, const char *file, int line)
{
    BlockHeader *h;

    if (size > SIZE_MAX - HEADER_SIZE - GUARD_SIZE) {
        return NULL;
    }
    h = (BlockHeader *)malloc(HEADER_SIZE + size + GUARD_SIZE);
    if (!h) {
        return NULL;
    }
    h->file  = file;
    h->line  = line;
    h->size  = size;
    h->magic = BLOCK_MAGIC;
    memset(user_ptr(h), FILL_NEW_BYTE, size);
    memset((unsigned char *)user_ptr(h) + size, GUARD_BYTE, GUARD_SIZE);
    link_block(h);
    return user_ptr(h);
}

void *core_try_alloc_at(size_t size, const char *file, int line)
{
    return tracked_alloc(size, file, line);
}

void *core_alloc_at(size_t size, const char *file, int line)
{
    void *p = tracked_alloc(size, file, line);
    if (!p) {
        core_panic_at(file, line, "out of memory allocating %zu bytes", size);
    }
    return p;
}

void *core_alloc_zero_at(size_t size, const char *file, int line)
{
    void *p = core_alloc_at(size, file, line);
    memset(p, 0, size);
    return p;
}

void core_free(void *ptr)
{
    BlockHeader *h;

    if (!ptr) {
        return;
    }
    h = header_of(ptr);
    if (h->magic == FREED_MAGIC) {
        core_panic("double free of block allocated at %s:%d", h->file, h->line);
    }
    if (h->magic != BLOCK_MAGIC) {
        core_panic("core_free of a pointer not allocated by core_alloc (%p)", ptr);
    }
    if (!guard_intact(h)) {
        core_panic("buffer overrun detected in block allocated at %s:%d (%zu bytes)",
                   h->file, h->line, h->size);
    }
    unlink_block(h);
    h->magic = FREED_MAGIC;
    memset(ptr, FILL_FREED_BYTE, h->size);
    free(h);
}

void *core_realloc_at(void *ptr, size_t size, const char *file, int line)
{
    /* Always moves the block, so stale pointers into the old block show up
     * as freed-memory patterns in debug builds. */
    void *p;

    if (!ptr) {
        return core_alloc_at(size, file, line);
    }
    p = core_alloc_at(size, file, line);
    memcpy(p, ptr, CORE_MIN(size, header_of(ptr)->size));
    core_free(ptr);
    return p;
}

void core_alloc_get_stats(CoreAllocStats *out)
{
    core_spin_lock(&g_lock);
    *out = g_stats;
    core_spin_unlock(&g_lock);
}

size_t core_alloc_report_leaks(CoreLeakReportFn report, void *user)
{
    BlockHeader *h;
    size_t count = 0;

    core_spin_lock(&g_lock);
    for (h = g_blocks; h; h = h->next) {
        if (report) {
            report(h->file, h->line, h->size, user);
        }
        count++;
    }
    core_spin_unlock(&g_lock);
    return count;
}

#else /* !CORE_DEBUG */

/* ---- Release implementation: thin wrappers over the C runtime ---------- */

void *core_try_alloc_at(size_t size, const char *file, int line)
{
    CORE_UNUSED(file);
    CORE_UNUSED(line);
    return malloc(size ? size : 1);
}

void *core_alloc_at(size_t size, const char *file, int line)
{
    void *p = malloc(size ? size : 1);
    if (CORE_UNLIKELY(!p)) {
        core_panic_at(file, line, "out of memory allocating %zu bytes", size);
    }
    return p;
}

void *core_alloc_zero_at(size_t size, const char *file, int line)
{
    void *p = calloc(1, size ? size : 1);
    if (CORE_UNLIKELY(!p)) {
        core_panic_at(file, line, "out of memory allocating %zu bytes", size);
    }
    return p;
}

void *core_realloc_at(void *ptr, size_t size, const char *file, int line)
{
    void *p = realloc(ptr, size ? size : 1);
    if (CORE_UNLIKELY(!p)) {
        core_panic_at(file, line, "out of memory reallocating %zu bytes", size);
    }
    return p;
}

void core_free(void *ptr)
{
    free(ptr);
}

void core_alloc_get_stats(CoreAllocStats *out)
{
    memset(out, 0, sizeof *out);
}

size_t core_alloc_report_leaks(CoreLeakReportFn report, void *user)
{
    CORE_UNUSED(report);
    CORE_UNUSED(user);
    return 0;
}

#endif
