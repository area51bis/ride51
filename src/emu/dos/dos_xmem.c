/*
 * emu/dos/dos_xmem.c - Extended memory (07 §7): the HMA and the pool of
 * RAM above it, handed out in blocks by the XMS driver (dos_xms.c) and,
 * the DPMI host and the EMM (its system blocks).
 *
 * The pool runs from the first page after the HMA to the end of RAM.
 * Blocks are whole 4 KB pages (DPMI hosts page them), kept in a table
 * whose index + 1 is the handle; free memory is what lies between used
 * blocks. Blocks are placed lowest first. A block grows in place when the
 * memory after it is free; otherwise it moves, its contents copied,
 * unless it is locked.
 */
#include "emu/dos/dos_internal.h"

#include <string.h>

#define HMA_END    0x10FFF0u
#define PAGE       0x1000u

static uint32_t pages_of(uint32_t kb)
{
    return (uint32_t)(((uint64_t)kb * 1024u + PAGE - 1) / PAGE * PAGE);
}

void dos_xmem_init(Dos *d)
{
    DosXmem *x = &d->xmem;
    memset(x, 0, sizeof(*x));
    x->base = (HMA_END + PAGE - 1) & ~(PAGE - 1);
    x->end = d->m->ram_size & ~(PAGE - 1);
    if (x->end < x->base) {
        x->end = x->base;   /* no pool */
    }
    x->hma_exists = d->m->ram_size >= HMA_END;
}

/* The used blocks by address (their indexes), for walking the gaps. */
static size_t sorted_blocks(const DosXmem *x, uint8_t *order)
{
    size_t n = 0, i, j;
    for (i = 0; i < DOS_XMS_HANDLES; i++) {
        if (x->blocks[i].used && x->blocks[i].size > 0) {
            for (j = n; j > 0 && x->blocks[order[j - 1]].start > x->blocks[i].start; j--) {
                order[j] = order[j - 1];
            }
            order[j] = (uint8_t)i;
            n++;
        }
    }
    return n;
}

/* The lowest gap of `size` bytes, skipping block `except` (its own space
 * counts as free); false if none. */
static bool find_gap(const DosXmem *x, uint32_t size, int except, uint32_t *at)
{
    uint8_t order[DOS_XMS_HANDLES];
    size_t n = sorted_blocks(x, order), i;
    uint32_t from = x->base;
    for (i = 0; i <= n; i++) {
        uint32_t to = x->end;
        if (i < n) {
            if ((int)order[i] == except) {
                continue;
            }
            to = x->blocks[order[i]].start;
        }
        if (to - from >= size) {
            *at = from;
            return true;
        }
        if (i < n) {
            from = x->blocks[order[i]].start + x->blocks[order[i]].size;
        }
    }
    return false;
}

static void gaps(const DosXmem *x, uint32_t *largest, uint32_t *total)
{
    uint8_t order[DOS_XMS_HANDLES];
    size_t n = sorted_blocks(x, order), i;
    uint32_t from = x->base;
    *largest = 0;
    *total = 0;
    for (i = 0; i <= n; i++) {
        uint32_t to = i < n ? x->blocks[order[i]].start : x->end;
        uint32_t gap = to - from;
        *total += gap;
        *largest = gap > *largest ? gap : *largest;
        if (i < n) {
            from = x->blocks[order[i]].start + x->blocks[order[i]].size;
        }
    }
}

uint32_t dos_xmem_largest_kb(const Dos *d)
{
    uint32_t largest, total;
    gaps(&d->xmem, &largest, &total);
    return largest / 1024;
}

uint32_t dos_xmem_free_kb(const Dos *d)
{
    uint32_t largest, total;
    gaps(&d->xmem, &largest, &total);
    return total / 1024;
}

DosXblock *dos_xmem_block(Dos *d, unsigned handle)
{
    if (handle == 0 || handle > DOS_XMS_HANDLES || !d->xmem.blocks[handle - 1].used ||
        d->xmem.blocks[handle - 1].system) {
        return NULL;
    }
    return &d->xmem.blocks[handle - 1];
}

unsigned dos_xmem_alloc_system(Dos *d, uint32_t kb, uint32_t *start)
{
    unsigned error;
    unsigned handle = dos_xmem_alloc(d, kb, &error);
    if (handle != 0) {
        d->xmem.blocks[handle - 1].system = true;
        *start = d->xmem.blocks[handle - 1].start;
    }
    return handle;
}

void dos_xmem_free_system(Dos *d, unsigned handle)
{
    if (handle != 0 && handle <= DOS_XMS_HANDLES) {
        d->xmem.blocks[handle - 1].used = false;
        d->xmem.blocks[handle - 1].system = false;
    }
}

unsigned dos_xmem_free_handles(const Dos *d)
{
    unsigned n = 0, i;
    for (i = 0; i < DOS_XMS_HANDLES; i++) {
        n += d->xmem.blocks[i].used ? 0 : 1;
    }
    return n;
}

unsigned dos_xmem_alloc(Dos *d, uint32_t kb, unsigned *error)
{
    DosXmem *x = &d->xmem;
    uint32_t size = pages_of(kb), at = x->base;
    unsigned i;
    for (i = 0; i < DOS_XMS_HANDLES && x->blocks[i].used; i++) {
    }
    if (i == DOS_XMS_HANDLES) {
        *error = XE_NO_HANDLES;
        return 0;
    }
    if (size > 0 && !find_gap(x, size, -1, &at)) {
        *error = XE_NO_MEMORY;
        return 0;
    }
    x->blocks[i].used = true;
    x->blocks[i].system = false;
    x->blocks[i].dpmi = false;
    x->blocks[i].start = at;
    x->blocks[i].size = size;
    x->blocks[i].kb = kb;
    x->blocks[i].locks = 0;
    *error = XE_NONE;
    return i + 1;
}

unsigned dos_xmem_free(Dos *d, unsigned handle)
{
    DosXblock *b = dos_xmem_block(d, handle);
    if (b == NULL) {
        return XE_HANDLE;
    }
    if (b->locks > 0) {
        return XE_LOCKED;
    }
    b->used = false;
    return XE_NONE;
}

/* Where the memory free after block `b` ends: the next block or the end. */
static uint32_t free_after(const DosXmem *x, const DosXblock *b)
{
    uint32_t next = x->end;
    unsigned i;
    for (i = 0; i < DOS_XMS_HANDLES; i++) {
        const DosXblock *o = &x->blocks[i];
        if (o != b && o->used && o->size > 0 && o->start > b->start && o->start < next) {
            next = o->start;
        }
    }
    return next;
}

unsigned dos_xmem_resize(Dos *d, unsigned handle, uint32_t kb)
{
    DosXmem *x = &d->xmem;
    DosXblock *b = dos_xmem_block(d, handle);
    uint32_t size = pages_of(kb), at;
    if (b == NULL) {
        return XE_HANDLE;
    }
    if (b->locks > 0) {
        return XE_LOCKED;
    }
    if (size > b->size && !(b->size > 0 && b->start + size <= free_after(x, b))) {
        /* it moves (the copy may overlap its old place) */
        if (!find_gap(x, size, (int)(b - x->blocks), &at)) {
            return XE_NO_MEMORY;
        }
        if (b->size > 0) {
            dos_copy_physical(d, at, b->start, b->size);
        }
        b->start = at;
    }
    b->size = size;
    b->kb = kb;
    return XE_NONE;
}

unsigned dos_xmem_lock(Dos *d, unsigned handle)
{
    DosXblock *b = dos_xmem_block(d, handle);
    if (b == NULL) {
        return XE_HANDLE;
    }
    if (b->locks == 0xFF) {
        return XE_LOCK_OVERFLOW;
    }
    b->locks++;
    return XE_NONE;
}

unsigned dos_xmem_unlock(Dos *d, unsigned handle)
{
    DosXblock *b = dos_xmem_block(d, handle);
    if (b == NULL) {
        return XE_HANDLE;
    }
    if (b->locks == 0) {
        return XE_NOT_LOCKED;
    }
    b->locks--;
    return XE_NONE;
}
