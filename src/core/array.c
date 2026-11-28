#include "core/array.h"

#include "core/alloc.h"

#include <string.h>

#define MIN_CAPACITY 8

void core_array_init(CoreArray *arr, size_t elem_size)
{
    CORE_ASSERT(elem_size > 0);
    arr->data = NULL;
    arr->count = 0;
    arr->capacity = 0;
    arr->elem_size = elem_size;
}

void core_array_fini(CoreArray *arr)
{
    core_free(arr->data);
    arr->data = NULL;
    arr->count = 0;
    arr->capacity = 0;
}

void core_array_reserve(CoreArray *arr, size_t capacity)
{
    if (capacity <= arr->capacity) {
        return;
    }
    if (arr->elem_size != 0 && capacity > SIZE_MAX / arr->elem_size) {
        core_panic("array capacity overflow (%zu elements)", capacity);
    }
    arr->data = core_realloc(arr->data, capacity * arr->elem_size);
    arr->capacity = capacity;
}

/* Ensures room for `extra` more elements, growing geometrically. */
static void grow_for(CoreArray *arr, size_t extra)
{
    size_t needed, capacity;

    if (extra > SIZE_MAX - arr->count) {
        core_panic("array count overflow");
    }
    needed = arr->count + extra;
    if (needed <= arr->capacity) {
        return;
    }
    capacity = arr->capacity < MIN_CAPACITY ? MIN_CAPACITY : arr->capacity + arr->capacity / 2;
    if (capacity < needed) {
        capacity = needed;
    }
    core_array_reserve(arr, capacity);
}

void core_array_resize(CoreArray *arr, size_t count)
{
    if (count > arr->count) {
        grow_for(arr, count - arr->count);
        memset((unsigned char *)arr->data + arr->count * arr->elem_size, 0,
               (count - arr->count) * arr->elem_size);
    }
    arr->count = count;
}

void core_array_clear(CoreArray *arr)
{
    arr->count = 0;
}

void *core_array_push_n(CoreArray *arr, size_t n)
{
    void *slot;
    grow_for(arr, n);
    slot = (unsigned char *)arr->data + arr->count * arr->elem_size;
    arr->count += n;
    return slot;
}

void *core_array_push(CoreArray *arr)
{
    return core_array_push_n(arr, 1);
}

void core_array_append(CoreArray *arr, const void *elem)
{
    memcpy(core_array_push(arr), elem, arr->elem_size);
}

void core_array_insert(CoreArray *arr, size_t index, const void *elem)
{
    unsigned char *base;

    CORE_ASSERT(index <= arr->count);
    grow_for(arr, 1);
    base = (unsigned char *)arr->data;
    memmove(base + (index + 1) * arr->elem_size, base + index * arr->elem_size,
            (arr->count - index) * arr->elem_size);
    memcpy(base + index * arr->elem_size, elem, arr->elem_size);
    arr->count++;
}

void core_array_remove(CoreArray *arr, size_t index)
{
    unsigned char *base = (unsigned char *)arr->data;

    CORE_ASSERT(index < arr->count);
    memmove(base + index * arr->elem_size, base + (index + 1) * arr->elem_size,
            (arr->count - index - 1) * arr->elem_size);
    arr->count--;
}

void core_array_remove_swap(CoreArray *arr, size_t index)
{
    unsigned char *base = (unsigned char *)arr->data;

    CORE_ASSERT(index < arr->count);
    arr->count--;
    if (index != arr->count) {
        memcpy(base + index * arr->elem_size, base + arr->count * arr->elem_size, arr->elem_size);
    }
}
