/*
 * emu/x86/x86_cache.c - Blocks of decoded instructions (07 §2).
 *
 * A block holds the uops of the instructions from an entry point to the
 * first control transfer, the end of its page, or X86_BLOCK_MAX
 * instructions. Blocks are found by the physical address of their first
 * instruction (and the code size) in a hash table. They live in an arena
 * of chunks that grows up to ARENA_MAX_CHUNKS (about a million decoded
 * instructions, far more than any DOS program runs) and is emptied all at
 * once only when that is full.
 *
 * Every page that holds decoded code is protected in the memory map and has
 * a bitmap of the bytes decoded from it. A write to a protected page that
 * touches decoded bytes drops every block of the page (they are marked dead
 * and leave the hash table) and unprotects it; a write to its other bytes
 * (data next to code) only costs the slow path. The bytes the prefetch
 * queue may hold after a block that does not end in a jump count as
 * decoded too, so a write to them always reaches x86_queue_capture.
 */
#include "emu/x86/x86_internal.h"

#include "core/alloc.h"
#include "core/assert.h"

#define X86_BLOCK_MAX   64
#define HASH_BITS       17
#define HASH_SIZE       (1u << HASH_BITS)
#define ARENA_CHUNK     ((size_t)8 << 20)
#define ARENA_MAX_CHUNKS 8
#define BITMAP_BYTES    (X86_PAGE_SIZE / 8)
#define JUMP_BITS       12
#define JUMP_SIZE       (1u << JUMP_BITS)

/* The jump cache: the block last found at a linear address, valid while
 * the CPU's chain_key (TLB generation and privilege) is the same and the
 * block is alive. It spares the translation and the hash of returns and
 * indirect jumps to places already seen. */
typedef struct JumpEntry {
    uint32_t  linear;
    uint32_t  key;
    X86Block *block;
} JumpEntry;

struct X86Cache {
    X86Cpu    *cpu;
    X86Block  *hash[HASH_SIZE];
    X86Block **page_blocks;      /* per physical page: its blocks */
    uint8_t  **code_bits;        /* per physical page: decoded bytes, or NULL */
    uint32_t  *pages;            /* pages with code, to empty on a flush */
    size_t     page_count, page_capacity;
    uint8_t   *chunks[ARENA_MAX_CHUNKS];
    unsigned   chunk_count;      /* allocated */
    unsigned   chunk;            /* being filled */
    size_t     used;             /* of that chunk */
    X86Uop     building[X86_BLOCK_MAX];
    X86CacheStats stats;
    uint32_t   generation;
    JumpEntry  jump[JUMP_SIZE];
};

static JumpEntry *jump_entry(X86Cache *k, uint32_t linear)
{
    return &k->jump[(linear ^ (linear >> JUMP_BITS)) & (JUMP_SIZE - 1)];
}

static uint32_t hash_of(uint32_t phys)
{
    return (phys * 0x9E3779B1u) >> (32 - HASH_BITS);
}

static X86Block **page_next(X86Block *b, uint32_t page)
{
    return &b->page_next[b->pages[0] == page ? 0 : 1];
}

static void hash_remove(X86Cache *k, X86Block *b)
{
    X86Block **at = &k->hash[hash_of(b->phys)];
    while (*at != NULL) {
        if (*at == b) {
            *at = b->hash_next;
            return;
        }
        at = &(*at)->hash_next;
    }
}

/* Drops every block of `page` and unprotects it. */
static void invalidate_page(X86Cache *k, uint32_t page)
{
    X86Block *b = k->page_blocks[page];
    while (b != NULL) {
        X86Block *next = *page_next(b, page);
        if (b->alive) {
            b->alive = false;
            hash_remove(k, b);
            k->stats.blocks_dropped++;
        }
        b = next;
    }
    k->page_blocks[page] = NULL;
    if (k->code_bits[page] != NULL) {
        memset(k->code_bits[page], 0, BITMAP_BYTES);
    }
    x86_memmap_unprotect(k->cpu->mem, page);
    k->cpu->stale = true;
    x86_event_update(k->cpu);
    k->stats.invalidations++;
}

void x86_cache_drop_page(X86Cache *k, uint32_t page)
{
    if (page < k->cpu->mem->page_count) {
        invalidate_page(k, page);
    }
}

void x86_cache_written(X86Cache *k, uint32_t address, uint32_t size)
{
    uint32_t page = address >> X86_PAGE_SHIFT;
    const uint8_t *bits;
    uint32_t i, first = address & X86_PAGE_MASK;
    if (page >= k->cpu->mem->page_count) {
        return;
    }
    bits = k->code_bits[page];
    if (bits == NULL) {
        x86_memmap_unprotect(k->cpu->mem, page);
        return;
    }
    for (i = first; i < first + size && i < X86_PAGE_SIZE; i++) {
        if (bits[i >> 3] & (1u << (i & 7))) {
            invalidate_page(k, page);
            return;
        }
    }
}

X86Cache *x86_cache_create(X86Cpu *c)
{
    X86Cache *k = CORE_NEW(X86Cache);
    uint32_t pages = c->mem->page_count;
    k->cpu = c;
    k->page_blocks = CORE_NEW_ARRAY(X86Block *, pages);
    k->code_bits = CORE_NEW_ARRAY(uint8_t *, pages);
    c->code_bits = k->code_bits;
    k->chunks[0] = (uint8_t *)core_alloc(ARENA_CHUNK);
    k->chunk_count = 1;
    return k;
}

void x86_cache_destroy(X86Cache *k)
{
    uint32_t i;
    if (k == NULL) {
        return;
    }
    x86_cache_flush(k);
    for (i = 0; i < k->cpu->mem->page_count; i++) {
        core_free(k->code_bits[i]);
    }
    core_free(k->page_blocks);
    core_free(k->code_bits);
    core_free(k->pages);
    for (i = 0; i < k->chunk_count; i++) {
        core_free(k->chunks[i]);
    }
    core_free(k);
}

void x86_cache_flush(X86Cache *k)
{
    size_t i;
    for (i = 0; i < k->page_count; i++) {
        uint32_t page = k->pages[i];
        k->page_blocks[page] = NULL;
        if (k->code_bits[page] != NULL) {
            memset(k->code_bits[page], 0, BITMAP_BYTES);
        }
        x86_memmap_unprotect(k->cpu->mem, page);
    }
    k->page_count = 0;
    memset(k->hash, 0, sizeof(k->hash));
    memset(k->jump, 0, sizeof(k->jump));   /* their blocks' memory is reused */
    k->chunk = 0;
    k->used = 0;
    k->generation++;
    k->cpu->resume = NULL;
    k->cpu->stale = true;
    x86_event_update(k->cpu);
    k->stats.flushes++;
}

void x86_cache_a20_changed(X86Cache *k)
{
    X86Block *b;
    uint32_t last = 0xFFFFFu >> X86_PAGE_SHIFT;   /* the page below 1 MB */
    if (k->cpu->s.cr[0] & X86_CR0_PE) {
        x86_cache_flush(k);   /* any linear address above 1 MB may move */
        return;
    }
    /* Blocks are found by physical address and chained by the physical
     * address of what follows, so they stay right. Only a block that runs
     * from the last page below 1 MB into the next one read its end from
     * the page that A20 chose (page 0 or the HMA). */
    if (last >= k->cpu->mem->page_count) {
        return;
    }
    for (b = k->page_blocks[last]; b != NULL; b = *page_next(b, last)) {
        if (b->alive && b->pages[1] != b->pages[0]) {
            b->alive = false;
            hash_remove(k, b);
            k->stats.blocks_dropped++;
        }
    }
}

const X86CacheStats *x86_cache_stats(const X86Cache *k)
{
    return &k->stats;
}

uint32_t x86_cache_generation(const X86Cache *k)
{
    return k->generation;
}

/* `size` bytes of the arena; when it is full, a new chunk, or (at the most
 * chunks) everything emptied. */
static void *arena_take(X86Cache *k, size_t size)
{
    void *p;
    if (k->used + size > ARENA_CHUNK) {
        if (k->chunk + 1 < k->chunk_count) {
            k->chunk++;
        } else if (k->chunk_count < ARENA_MAX_CHUNKS) {
            k->chunks[k->chunk_count] = (uint8_t *)core_alloc(ARENA_CHUNK);
            k->chunk = k->chunk_count++;
        } else {
            x86_cache_flush(k);
        }
        k->used = 0;
    }
    p = k->chunks[k->chunk] + k->used;
    k->used += size;
    return p;
}

/* Marks [first, first + size) of `page` as decoded code. */
static void mark_code(X86Cache *k, uint32_t page, uint32_t first, uint32_t size)
{
    uint8_t *bits;
    uint32_t i;
    if (k->code_bits[page] == NULL) {
        k->code_bits[page] = (uint8_t *)core_alloc_zero(BITMAP_BYTES);
    }
    bits = k->code_bits[page];
    for (i = first; i < first + size; i++) {
        bits[i >> 3] = (uint8_t)(bits[i >> 3] | (1u << (i & 7)));
    }
}

/* Adds `b` to the list of `page` and protects the page. */
static void attach_page(X86Cache *k, X86Block *b, unsigned slot, uint32_t page)
{
    if (k->page_blocks[page] == NULL && !x86_memmap_protected(k->cpu->mem, page)) {
        if (k->page_count == k->page_capacity) {
            k->page_capacity = k->page_capacity ? k->page_capacity * 2 : 64;
            k->pages = (uint32_t *)core_realloc(k->pages, k->page_capacity * sizeof(uint32_t));
        }
        k->pages[k->page_count++] = page;
    }
    b->pages[slot] = page;
    b->page_next[slot] = k->page_blocks[page];
    k->page_blocks[page] = b;
    x86_memmap_protect(k->cpu->mem, page);
}

/* Copies up to `want` bytes of code at physical `phys` (into the next page,
 * `next_phys`, when that page is RAM or ROM; X86_TLB_NONE: not to be
 * read); returns how many could be read. */
static size_t code_bytes(const X86Cpu *c, uint32_t phys, uint32_t next_phys, uint8_t *out,
                         size_t want)
{
    const X86MemMap *m = c->mem;
    uint32_t page = phys >> X86_PAGE_SHIFT;
    size_t in_page = X86_PAGE_SIZE - (phys & X86_PAGE_MASK);
    size_t n = want < in_page ? want : in_page;
    uint32_t next_page = next_phys >> X86_PAGE_SHIFT;
    memcpy(out, m->host_read[page] + (phys & X86_PAGE_MASK), n);
    if (n < want && next_phys != X86_TLB_NONE && next_page < m->page_count &&
        m->host_read[next_page] != NULL) {
        size_t more = want - n;
        memcpy(out + n, m->host_read[next_page], more);
        n += more;
    }
    return n;
}

void x86_uop_decode(X86Cpu *c, const uint8_t *bytes, size_t avail, bool code32, X86Uop *u)
{
    X86Insn in;
    if (x86_decode(&c->decoder, bytes, avail, code32, &in) == X86_DECODE_OK) {
        x86_uop_build(c, &in, u);
    } else {
        x86_uop_fault(u, X86_EXC_GP);
    }
}

size_t x86_fetch_insn(X86Cpu *c, uint32_t linear, size_t room, uint8_t *bytes, size_t known,
                      bool code32)
{
    size_t in_page = X86_PAGE_SIZE - (linear & X86_PAGE_MASK);
    size_t avail = room < in_page ? room : in_page;
    size_t i;
    X86Insn in;
    avail = avail > known ? avail : known;
    for (i = known; i < avail; i++) {
        bytes[i] = (uint8_t)x86_linear_read(c, linear + (uint32_t)i, 1);
    }
    if (avail < room && x86_decode(&c->decoder, bytes, avail, code32, &in) == X86_DECODE_SHORT) {
        for (i = avail; i < room; i++) {
            bytes[i] = (uint8_t)x86_linear_read(c, linear + (uint32_t)i, 1);
        }
        avail = room;
    }
    return avail;
}

/* The one instruction at CS:EIP (physical `phys`), decoded without caching
 * (code outside RAM and ROM, a block that would run past the CS limit, an
 * instruction across a page boundary). */
static X86Block *build_single(X86Cpu *c, uint32_t linear, uint32_t phys, uint32_t room,
                              bool code32)
{
    X86Block *b = c->single_block;
    uint8_t bytes[X86_MAX_INSN_LENGTH];
    size_t avail = x86_fetch_insn(c, linear, room < X86_MAX_INSN_LENGTH ? room
                                                                        : X86_MAX_INSN_LENGTH,
                                  bytes, 0, code32);
    x86_uop_decode(c, bytes, avail, code32, &b->uops[0]);
    b->breakpoint = x86_is_breakpoint(c, phys);
    b->count = 1;
    b->alive = true;
    b->code32 = code32;
    b->bytes = b->uops[0].length;
    return b;
}

/* A block from `phys` (`linear`), or NULL when its first instruction runs
 * into bytes the block cannot cover (another page that is not RAM or ROM,
 * or any other page under paging: blocks keep to their page then, since
 * the next page's mapping may change). */
static X86Block *build(X86Cache *k, uint32_t linear, uint32_t phys, uint32_t room, bool code32)
{
    X86Cpu *c = k->cpu;
    uint32_t offset = 0, span, first;
    unsigned count = 0;
    bool crossed = false;
    size_t size;
    X86Block *b;
    while (count < X86_BLOCK_MAX) {
        uint8_t bytes[X86_MAX_INSN_LENGTH];
        uint32_t at = phys + offset;
        uint32_t next = (linear + offset + X86_PAGE_SIZE) & ~X86_PAGE_MASK & c->a20_mask;
        size_t want = room - offset < X86_MAX_INSN_LENGTH ? room - offset : X86_MAX_INSN_LENGTH;
        size_t avail = code_bytes(c, at, c->paging ? X86_TLB_NONE : next, bytes, want);
        X86Insn in;
        X86Uop *u = &k->building[count];
        if (count > 0 && c->break_count > 0 && x86_is_breakpoint(c, at)) {
            break;   /* a breakpoint starts a block of its own */
        }
        if (x86_decode(&c->decoder, bytes, avail, code32, &in) != X86_DECODE_OK) {
            if (count > 0) {
                break;   /* the bad bytes start a block of their own if reached */
            }
            if (avail < want) {
                return NULL;   /* it goes on where blocks do not reach */
            }
            x86_uop_fault(u, X86_EXC_GP);
        } else {
            x86_uop_build(c, &in, u);
        }
        count++;
        crossed = (at & X86_PAGE_MASK) + u->length > X86_PAGE_SIZE;
        offset += u->length;
        if ((u->flags & X86_UOP_END) || crossed || u->length == 0 ||
            ((phys + offset) & X86_PAGE_MASK) == 0 || offset >= room) {
            break;
        }
    }
    size = (sizeof(X86Block) + count * sizeof(X86Uop) + 15) & ~(size_t)15;
    b = (X86Block *)arena_take(k, size);
    memset(b, 0, sizeof(*b));
    memcpy(b->uops, k->building, count * sizeof(X86Uop));
    b->phys = phys;
    b->bytes = offset;
    b->count = (uint16_t)count;
    b->code32 = code32;
    b->alive = true;
    b->breakpoint = c->break_count > 0 && x86_is_breakpoint(c, phys);
    b->generation = k->generation;
    b->hash_next = k->hash[hash_of(phys)];
    k->hash[hash_of(phys)] = b;
    /* The bytes the block covers, and those the queue may hold after it. */
    span = offset;
    if (!(k->building[count - 1].flags & X86_UOP_JUMP)) {
        span += room - offset < c->queue_size ? room - offset : c->queue_size;
    }
    first = X86_PAGE_SIZE - (phys & X86_PAGE_MASK);
    attach_page(k, b, 0, phys >> X86_PAGE_SHIFT);
    if (span > first && c->paging) {
        span = first;   /* under paging the next page may change its mapping: see 07 §2 */
    }
    if (span > first) {
        uint32_t next = ((linear + first) & c->a20_mask) >> X86_PAGE_SHIFT;
        mark_code(k, phys >> X86_PAGE_SHIFT, phys & X86_PAGE_MASK, first);
        if (next < c->mem->page_count && c->mem->host_read[next] != NULL) {
            attach_page(k, b, 1, next);
            mark_code(k, next, 0, span - first);
        } else {
            b->pages[1] = b->pages[0];   /* only the queue reaches there: nothing to see */
        }
    } else {
        b->pages[1] = b->pages[0];
        mark_code(k, phys >> X86_PAGE_SHIFT, phys & X86_PAGE_MASK, span);
    }
    k->stats.blocks_built++;
    k->stats.instructions_decoded += count;
    return b;
}

/* The block at `phys` in the hash table, if it fits the room. */
static X86Block *hash_find(X86Cache *k, uint32_t phys, uint32_t room, bool code32, bool *absent)
{
    X86Block *b;
    for (b = k->hash[hash_of(phys)]; b != NULL; b = b->hash_next) {
        if (b->phys == phys && b->code32 == code32) {
            *absent = false;
            return b->bytes <= room ? b : NULL;
        }
    }
    *absent = true;
    return NULL;
}

X86Block *x86_cache_lookup(X86Cpu *c)
{
    X86Cache *k = c->cache;
    const X86Segment *cs = &c->s.seg[X86_CS];
    uint32_t eip = c->s.eip;
    uint32_t linear = cs->base + eip;
    bool code32 = (cs->attr & X86_SEG_ATTR_BIG) != 0;
    uint32_t room = eip > cs->limit ? 0 : cs->limit - eip + 1;   /* 0: all 4 GB */
    JumpEntry *j = jump_entry(k, linear);
    uint32_t phys, page;
    bool absent;
    X86Block *b;
    if (j->linear == linear && j->key == c->chain_key && j->block != NULL && j->block->alive &&
        x86_block_fits(c, j->block)) {
        return j->block;
    }
    if (room == 0 && eip > cs->limit) {
        x86_fault(c, X86_EXC_GP);
    }
    phys = x86_code_phys(c, linear);
    page = phys >> X86_PAGE_SHIFT;
    if (room == 0 || room > 0x10000) {
        room = 0x10000;   /* enough for any block */
    }
    b = hash_find(k, phys, room, code32, &absent);
    if (b == NULL && absent && page < c->mem->page_count && c->mem->host_read[page] != NULL) {
        b = build(k, linear, phys, room, code32);
        if (b != NULL && b->bytes > room) {
            b = NULL;
        }
    }
    if (b == NULL) {
        return build_single(c, linear, phys, room, code32);
    }
    j->linear = linear;
    j->key = c->chain_key;
    j->block = b;
    return b;
}
