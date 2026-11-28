/*
 * core/ring.c - The single-producer single-consumer ring.
 */
#include "core/ring.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <string.h>

void core_ring_init(CoreRing *r, size_t capacity, size_t item_size)
{
    size_t c = 1;
    CORE_ASSERT(item_size > 0);
    while (c < capacity) {
        c <<= 1;
    }
    r->capacity = c;
    r->item_size = item_size;
    r->data = (uint8_t *)core_alloc(c * item_size);
    core_atomic_store_i64(&r->written, 0);
    core_atomic_store_i64(&r->read, 0);
}

void core_ring_fini(CoreRing *r)
{
    core_free(r->data);
    r->data = NULL;
}

/* Copies `count` items between the ring at item `at` (wrapping) and `flat`. */
static void copy(CoreRing *r, uint64_t at, void *flat, size_t count, bool into_ring)
{
    size_t first = (size_t)(at & (r->capacity - 1));
    size_t run = count < r->capacity - first ? count : r->capacity - first;
    uint8_t *ring = r->data + first * r->item_size, *f = (uint8_t *)flat;
    if (into_ring) {
        memcpy(ring, f, run * r->item_size);
        memcpy(r->data, f + run * r->item_size, (count - run) * r->item_size);
    } else {
        memcpy(f, ring, run * r->item_size);
        memcpy(f + run * r->item_size, r->data, (count - run) * r->item_size);
    }
}

size_t core_ring_write(CoreRing *r, const void *items, size_t count)
{
    uint64_t w = (uint64_t)core_atomic_load_i64(&r->written);
    uint64_t rd = (uint64_t)core_atomic_load_i64(&r->read);
    size_t room = r->capacity - (size_t)(w - rd);
    if (count > room) {
        count = room;
    }
    copy(r, w, (void *)(uintptr_t)items, count, true);
    core_atomic_store_i64(&r->written, (int64_t)(w + count));
    return count;
}

size_t core_ring_read(CoreRing *r, void *items, size_t count)
{
    uint64_t rd = (uint64_t)core_atomic_load_i64(&r->read);
    uint64_t w = (uint64_t)core_atomic_load_i64(&r->written);
    size_t there = (size_t)(w - rd);
    if (count > there) {
        count = there;
    }
    copy(r, rd, items, count, false);
    core_atomic_store_i64(&r->read, (int64_t)(rd + count));
    return count;
}

size_t core_ring_count(const CoreRing *r)
{
    uint64_t w = (uint64_t)core_atomic_load_i64(&r->written);
    return (size_t)(w - (uint64_t)core_atomic_load_i64(&r->read));
}
