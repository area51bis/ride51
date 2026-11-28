#include "core/arena.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <string.h>

struct CoreArenaBlock {
    CoreArenaBlock *prev;       /* older block */
    size_t          capacity;   /* usable bytes after the header */
    size_t          used;
};

#define BLOCK_HEADER_SIZE CORE_ALIGN_UP(sizeof(CoreArenaBlock), CORE_MAX_ALIGN)

static unsigned char *block_data(CoreArenaBlock *b)
{
    return (unsigned char *)b + BLOCK_HEADER_SIZE;
}

static CoreArenaBlock *block_new(size_t capacity, CoreArenaBlock *prev)
{
    CoreArenaBlock *b;

    if (capacity > SIZE_MAX - BLOCK_HEADER_SIZE) {
        core_panic("arena block size overflow (%zu)", capacity);
    }
    b = (CoreArenaBlock *)core_alloc(BLOCK_HEADER_SIZE + capacity);
    b->prev = prev;
    b->capacity = capacity;
    b->used = 0;
    return b;
}

void core_arena_init(CoreArena *arena, size_t block_size)
{
    arena->current = NULL;
    arena->block_size = block_size ? block_size : CORE_ARENA_DEFAULT_BLOCK_SIZE;
}

void core_arena_fini(CoreArena *arena)
{
    CoreArenaBlock *b = arena->current;
    while (b) {
        CoreArenaBlock *prev = b->prev;
        core_free(b);
        b = prev;
    }
    arena->current = NULL;
}

/* Offset inside `b` where an allocation with `align` would start. Block data
 * is CORE_MAX_ALIGN aligned, so aligning the offset aligns the address for any
 * align <= CORE_MAX_ALIGN. */
static size_t aligned_offset(const CoreArenaBlock *b, size_t align)
{
    return CORE_ALIGN_UP(b->used, align);
}

void *core_arena_alloc_aligned(CoreArena *arena, size_t size, size_t align)
{
    CoreArenaBlock *b = arena->current;
    size_t offset;

    CORE_ASSERT(CORE_IS_POW2(align) && align <= CORE_MAX_ALIGN);

    if (b) {
        offset = aligned_offset(b, align);
        if (offset <= b->capacity && size <= b->capacity - offset) {
            b->used = offset + size;
            return block_data(b) + offset;
        }
    }

    /* A new block is needed: oversized requests get a block of their own. */
    b = block_new(CORE_MAX(arena->block_size, size), arena->current);
    arena->current = b;
    b->used = size;
    return block_data(b);
}

void *core_arena_alloc_zero_aligned(CoreArena *arena, size_t size, size_t align)
{
    void *p = core_arena_alloc_aligned(arena, size, align);
    memset(p, 0, size);
    return p;
}

void *core_arena_copy(CoreArena *arena, const void *src, size_t size)
{
    void *p = core_arena_alloc_aligned(arena, size, 1);
    if (size) {
        memcpy(p, src, size);
    }
    return p;
}

char *core_arena_strndup(CoreArena *arena, const char *src, size_t len)
{
    char *p;

    if (len == SIZE_MAX) {
        core_panic("arena string size overflow");
    }
    p = (char *)core_arena_alloc_aligned(arena, len + 1, 1);
    if (len) {
        memcpy(p, src, len);
    }
    p[len] = '\0';
    return p;
}

size_t core_arena_array_size(size_t count, size_t elem_size)
{
    if (elem_size != 0 && count > SIZE_MAX / elem_size) {
        core_panic("arena array size overflow (%zu x %zu)", count, elem_size);
    }
    return count * elem_size;
}

CoreArenaMark core_arena_mark(const CoreArena *arena)
{
    CoreArenaMark mark;
    mark.block = arena->current;
    mark.used = arena->current ? arena->current->used : 0;
    return mark;
}

void core_arena_reset_to_mark(CoreArena *arena, CoreArenaMark mark)
{
    while (arena->current != mark.block) {
        CoreArenaBlock *prev;
        CORE_VERIFY(arena->current != NULL); /* mark must belong to this arena */
        prev = arena->current->prev;
        core_free(arena->current);
        arena->current = prev;
    }
    if (arena->current) {
        arena->current->used = mark.used;
    }
}

void core_arena_reset(CoreArena *arena)
{
    CoreArenaBlock *b = arena->current;

    if (!b) {
        return;
    }
    while (b->prev) {
        CoreArenaBlock *prev = b->prev;
        core_free(b);
        b = prev;
    }
    b->used = 0;
    arena->current = b;
}

size_t core_arena_used_bytes(const CoreArena *arena)
{
    const CoreArenaBlock *b;
    size_t total = 0;
    for (b = arena->current; b; b = b->prev) {
        total += b->used;
    }
    return total;
}
