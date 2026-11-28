/* emu/x86/x86_mem.c - Physical memory map of the x86 core. */
#include "emu/x86/x86_mem.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <string.h>

void x86_memmap_init(X86MemMap *map, uint32_t size)
{
    uint32_t pages = (uint32_t)(((uint64_t)size + X86_PAGE_MASK) >> X86_PAGE_SHIFT);
    memset(map, 0, sizeof(*map));
    map->page_count = pages;
    map->read = CORE_NEW_ARRAY(uint8_t *, pages);
    map->write = CORE_NEW_ARRAY(uint8_t *, pages);
    map->protected_write = CORE_NEW_ARRAY(uint8_t *, pages);
    map->host_read = CORE_NEW_ARRAY(uint8_t *, pages);
    map->host_write = CORE_NEW_ARRAY(uint8_t *, pages);
    map->code = CORE_NEW_ARRAY(uint8_t, pages);
    map->watch = CORE_NEW_ARRAY(uint8_t, pages);
}

void x86_memmap_fini(X86MemMap *map)
{
    core_free(map->read);
    core_free(map->write);
    core_free(map->protected_write);
    core_free(map->host_read);
    core_free(map->host_write);
    core_free(map->code);
    core_free(map->watch);
    memset(map, 0, sizeof(*map));
}

/* The observer hears of a write to protected memory. */
static void notify(const X86MemMap *map, uint32_t address, uint32_t size)
{
    if (map->observer.written != NULL) {
        map->observer.written(map->observer.user, address, size);
    }
}

/* The pointers the fast paths may use from the page's state. */
static void refresh(X86MemMap *map, uint32_t p)
{
    unsigned watch = map->watch[p];
    map->read[p] = watch & X86_PAGE_WATCH_READ ? NULL : map->host_read[p];
    map->write[p] = map->code[p] || (watch & X86_PAGE_WATCH_WRITE) ? NULL : map->host_write[p];
    map->protected_write[p] = map->code[p] && !(watch & X86_PAGE_WATCH_WRITE)
                                  ? map->host_write[p] : NULL;
}

static void watched(const X86MemMap *map, uint32_t address, uint32_t size, bool write)
{
    if (map->watcher.accessed != NULL) {
        map->watcher.accessed(map->watcher.user, address, size, write);
    }
}

static void remap(X86MemMap *map, uint32_t address, uint32_t size, uint8_t *host,
                  bool writable)
{
    uint32_t page = address >> X86_PAGE_SHIFT;
    uint32_t count = size >> X86_PAGE_SHIFT;
    uint32_t i;
    CORE_ASSERT((address & X86_PAGE_MASK) == 0 && (size & X86_PAGE_MASK) == 0);
    for (i = 0; i < count && page + i < map->page_count; i++) {
        uint32_t p = page + i;
        if (map->code[p]) {
            notify(map, p << X86_PAGE_SHIFT, X86_PAGE_SIZE);
            map->code[p] = 0;
        }
        map->host_read[p] = host != NULL ? host + (size_t)i * X86_PAGE_SIZE : NULL;
        map->host_write[p] = host != NULL && writable ? host + (size_t)i * X86_PAGE_SIZE : NULL;
        refresh(map, p);
    }
    if (map->observer.remapped != NULL) {
        map->observer.remapped(map->observer.user, page, count);
    }
}

void x86_memmap_map(X86MemMap *map, uint32_t address, uint32_t size, uint8_t *host,
                    bool writable)
{
    remap(map, address, size, host, writable);
}

void x86_memmap_unmap(X86MemMap *map, uint32_t address, uint32_t size)
{
    remap(map, address, size, NULL, false);
}

uint8_t x86_memmap_read8(const X86MemMap *map, uint32_t address)
{
    uint32_t page = address >> X86_PAGE_SHIFT;
    if (page < map->page_count) {
        if (map->read[page] != NULL) {
            return map->read[page][address & X86_PAGE_MASK];
        }
        if (map->host_read[page] != NULL) {   /* watched */
            watched(map, address, 1, false);
            return map->host_read[page][address & X86_PAGE_MASK];
        }
    }
    if (map->handlers.read8 != NULL) {
        return map->handlers.read8(map->handlers.user, address);
    }
    return 0xFF;
}

uint8_t x86_memmap_peek8(const X86MemMap *map, uint32_t address)
{
    uint32_t page = address >> X86_PAGE_SHIFT;
    if (page < map->page_count && map->host_read[page] != NULL) {
        return map->host_read[page][address & X86_PAGE_MASK];
    }
    if (map->handlers.peek8 != NULL) {
        return map->handlers.peek8(map->handlers.user, address);
    }
    return x86_memmap_read8(map, address);
}

void x86_memmap_write8(const X86MemMap *map, uint32_t address, uint8_t value)
{
    uint32_t page = address >> X86_PAGE_SHIFT;
    if (page < map->page_count) {
        if (map->write[page] != NULL) {
            map->write[page][address & X86_PAGE_MASK] = value;
            return;
        }
        if (map->host_write[page] != NULL) {
            /* The observer may unprotect the page; the pointer stays valid.
             * A write to ROM changes nothing, so it tells no one. */
            uint8_t *p = map->host_write[page];
            if (map->watch[page] & X86_PAGE_WATCH_WRITE) {
                watched(map, address, 1, true);
            }
            if (map->code[page]) {
                notify(map, address, 1);
            }
            p[address & X86_PAGE_MASK] = value;
            return;
        }
    }
    if (map->handlers.write8 != NULL) {
        map->handlers.write8(map->handlers.user, address, value);
    }
}

void x86_memmap_protect(X86MemMap *map, uint32_t page)
{
    if (page < map->page_count && !map->code[page]) {
        map->code[page] = 1;
        refresh(map, page);
        if (map->observer.protected_page != NULL) {
            map->observer.protected_page(map->observer.user, page);
        }
    }
}

void x86_memmap_unprotect(X86MemMap *map, uint32_t page)
{
    if (page < map->page_count && map->code[page]) {
        map->code[page] = 0;
        refresh(map, page);
    }
}

void x86_memmap_watch(X86MemMap *map, uint32_t page, unsigned watch)
{
    if (page < map->page_count && map->watch[page] != watch) {
        map->watch[page] = (uint8_t)watch;
        refresh(map, page);
        if (map->observer.remapped != NULL) {
            map->observer.remapped(map->observer.user, page, 1);
        }
    }
}

void x86_memmap_touch(const X86MemMap *map, uint32_t address, uint32_t size)
{
    uint64_t end = (uint64_t)address + size;
    uint64_t a = address;
    while (a < end) {
        uint32_t page = (uint32_t)(a >> X86_PAGE_SHIFT);
        uint64_t page_end = ((uint64_t)page + 1) << X86_PAGE_SHIFT;
        uint64_t stop = page_end < end ? page_end : end;
        if (page < map->page_count && (map->watch[page] & X86_PAGE_WATCH_WRITE)) {
            watched(map, (uint32_t)a, (uint32_t)(stop - a), true);
        }
        if (x86_memmap_protected(map, page)) {
            notify(map, (uint32_t)a, (uint32_t)(stop - a));
        }
        a = stop;
    }
}
