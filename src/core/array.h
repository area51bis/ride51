/*
 * core/array.h - Growable array of fixed-size elements (no templates, D-017).
 *
 * The element size is set at init. Typed access goes through CORE_ARRAY_AT /
 * CORE_ARRAY_DATA, which cast to the element type. Growth is geometric
 * (x1.5, minimum 8), so push is amortized O(1).
 *
 * Ownership: the array owns its buffer. Pointers into it are invalidated by
 * any call that can grow it (push, insert, reserve, resize).
 *
 * Thread-safety: none.
 */
#ifndef CORE_ARRAY_H
#define CORE_ARRAY_H

#include "core/assert.h"
#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef struct CoreArray {
    void  *data;
    size_t count;
    size_t capacity;
    size_t elem_size;
} CoreArray;

void core_array_init(CoreArray *arr, size_t elem_size);
void core_array_fini(CoreArray *arr);

void core_array_reserve(CoreArray *arr, size_t capacity);
void core_array_resize(CoreArray *arr, size_t count);      /* new elements are zeroed */
void core_array_clear(CoreArray *arr);                     /* keeps the buffer */

/* Appends one element (or n) and returns a pointer to the uninitialized slot(s). */
void *core_array_push(CoreArray *arr);
void *core_array_push_n(CoreArray *arr, size_t n);

/* Appends a copy of `elem`. */
void core_array_append(CoreArray *arr, const void *elem);

/* Inserts a copy of `elem` at `index`, shifting later elements up. */
void core_array_insert(CoreArray *arr, size_t index, const void *elem);

/* Removes the element at `index`, preserving order (O(n)). */
void core_array_remove(CoreArray *arr, size_t index);

/* Removes the element at `index` by moving the last element into it (O(1)). */
void core_array_remove_swap(CoreArray *arr, size_t index);

CORE_INLINE void *core_array_at(const CoreArray *arr, size_t index)
{
    CORE_ASSERT(index < arr->count);
    return (unsigned char *)arr->data + index * arr->elem_size;
}

#define CORE_ARRAY_AT(arr, type, index) ((type *)core_array_at((arr), (index)))
#define CORE_ARRAY_DATA(arr, type)      ((type *)(arr)->data)

CORE_EXTERN_C_END

#endif /* CORE_ARRAY_H */
