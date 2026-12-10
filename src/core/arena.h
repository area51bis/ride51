/*
 * core/arena.h - Region (arena) allocator for phase-scoped data.
 *
 * Used for data that lives and dies together: parsed JSON documents, ASTs,
 * compiler passes, per-frame scratch (02 §6). Individual allocations are
 * never freed. The whole arena is reset or destroyed at once, optionally
 * back to a saved mark.
 *
 * Ownership: the arena owns all memory it hands out. Pointers become invalid
 * on core_arena_fini, on core_arena_reset, or on core_arena_reset_to_mark for memory
 * allocated after the mark.
 *
 * Thread-safety: none. An arena belongs to one thread at a time.
 */
#ifndef CORE_ARENA_H
#define CORE_ARENA_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef struct CoreArenaBlock CoreArenaBlock;

typedef struct CoreArena {
    CoreArenaBlock *current;     /* block being filled (head of the chain) */
    size_t          block_size;  /* default size of new blocks */
} CoreArena;

typedef struct CoreArenaMark {
    CoreArenaBlock *block;
    size_t          used;
} CoreArenaMark;

#define CORE_ARENA_DEFAULT_BLOCK_SIZE (64u * 1024u)

/* Alignment of a type, without C11 _Alignof: the compiler's operator (a type
 * defined inside offsetof is not C++, MSVC warns of it and clang calls it C23's),
 * else that offsetof. */
#if defined(CORE_COMPILER_MSVC)
#  define CORE_ALIGNOF(type) __alignof(type)
#elif defined(CORE_COMPILER_GNU_LIKE)
#  define CORE_ALIGNOF(type) __alignof__(type)
#else
#  define CORE_ALIGNOF(type) offsetof(struct { char c; type t; }, t)
#endif

/* `block_size` 0 selects CORE_ARENA_DEFAULT_BLOCK_SIZE. No memory is allocated
 * until the first allocation. */
void core_arena_init(CoreArena *arena, size_t block_size);
void core_arena_fini(CoreArena *arena);

/* Returns `size` bytes aligned to `align` (a power of two). Panics on OOM. */
void *core_arena_alloc_aligned(CoreArena *arena, size_t size, size_t align);
void *core_arena_alloc_zero_aligned(CoreArena *arena, size_t size, size_t align);

/* Copies `size` bytes (unaligned, e.g. string data). */
void *core_arena_copy(CoreArena *arena, const void *src, size_t size);

/* Copies `len` bytes and appends a NUL terminator. */
char *core_arena_strndup(CoreArena *arena, const char *src, size_t len);

#define CORE_ARENA_NEW(arena, type) \
    ((type *)core_arena_alloc_zero_aligned((arena), sizeof(type), CORE_ALIGNOF(type)))
#define CORE_ARENA_NEW_ARRAY(arena, type, n) \
    ((type *)core_arena_alloc_zero_aligned((arena), core_arena_array_size((n), sizeof(type)), \
                                           CORE_ALIGNOF(type)))

/* count * elem_size with overflow check (panics on overflow). */
size_t core_arena_array_size(size_t count, size_t elem_size);

CoreArenaMark core_arena_mark(const CoreArena *arena);
void          core_arena_reset_to_mark(CoreArena *arena, CoreArenaMark mark);

/* Frees everything except the first block, which is kept for reuse. */
void core_arena_reset(CoreArena *arena);

/* Total bytes handed out (for diagnostics and tests). */
size_t core_arena_used_bytes(const CoreArena *arena);

CORE_EXTERN_C_END

#endif /* CORE_ARENA_H */
