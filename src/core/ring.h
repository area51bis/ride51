/*
 * core/ring.h - A lock-free ring of fixed-size items for one producer
 * thread and one consumer thread (02 §7: emulators' audio samples to the
 * audio thread).
 *
 * The producer only writes and the consumer only reads; each moves its own
 * index (64-bit, never wrapping in practice) with release stores, and sees
 * the other's with acquire loads. Neither ever waits: a write takes what
 * fits, a read gives what is there.
 *
 * Thread-safety: core_ring_write on one thread, core_ring_read on one
 * other; core_ring_count from either. Ownership: the ring owns its buffer.
 */
#ifndef CORE_RING_H
#define CORE_RING_H

#include "core/atomic.h"

CORE_EXTERN_C_BEGIN

typedef struct CoreRing {
    uint8_t      *data;
    size_t        item_size;
    size_t        capacity;   /* items, a power of two */
    CoreAtomicI64 written;    /* items written since the start */
    CoreAtomicI64 read;       /* items read since the start */
} CoreRing;

/* Room for at least `capacity` items of `item_size` bytes. */
void core_ring_init(CoreRing *ring, size_t capacity, size_t item_size);
void core_ring_fini(CoreRing *ring);

/* Writes up to `count` items; returns how many fitted. */
size_t core_ring_write(CoreRing *ring, const void *items, size_t count);

/* Reads up to `count` items; returns how many there were. */
size_t core_ring_read(CoreRing *ring, void *items, size_t count);

/* Items waiting to be read. */
size_t core_ring_count(const CoreRing *ring);

CORE_EXTERN_C_END

#endif /* CORE_RING_H */
