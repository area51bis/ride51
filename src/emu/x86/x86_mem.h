/*
 * emu/x86/x86_mem.h - Physical memory map seen by the x86 core.
 *
 * The physical address space is cut into 4 KB pages. Each page has a host
 * pointer for reading and one for writing (11 §3: memory access through page
 * tables of direct host pointers). A NULL pointer sends the access to the
 * slow handlers instead: ROM pages have a read pointer and no write pointer,
 * devices (video memory with planes, later) have neither.
 *
 * Each page's host pointers are kept (host_read, host_write); read and
 * write are those the fast paths may use, which a page's state takes
 * away: decoded code takes the write pointer, a watch (a debugger's data
 * breakpoint) the pointers of the accesses it watches. The slow path still
 * reaches the page's memory through its host pointers, after telling the
 * watcher (data breakpoints) or the observer (code written). Instruction
 * fetches read host_read: watches see data, not code.
 *
 * Code pages: the CPU keeps decoded instructions of the pages it executes
 * (x86_cache.c). It protects such a page with x86_memmap_protect, which moves
 * its write pointer aside, so writes to it take the slow path and the CPU's
 * observer hears of them (self-modifying code, programs loaded over old
 * ones) at no cost to other writes. Anything that writes guest memory goes
 * through x86_memmap_write8, the CPU, or, when host code fills guest RAM
 * directly (a DOS file read), calls x86_memmap_touch afterwards.
 *
 * The map does not own the memory it points to: the machine that builds it
 * (emu/pc) allocates RAM and ROM and keeps them alive while the map is used.
 * Addresses beyond the pages of the map always go to the slow handlers.
 *
 * Thread-safety: none; a map belongs to one machine and its emulation thread.
 */
#ifndef EMU_X86_X86_MEM_H
#define EMU_X86_X86_MEM_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define X86_PAGE_SHIFT 12
#define X86_PAGE_SIZE  (1u << X86_PAGE_SHIFT)
#define X86_PAGE_MASK  (X86_PAGE_SIZE - 1u)

/* Accesses to pages without a host pointer. Without handlers, reads give
 * 0xFF (an empty bus) and writes are dropped. */
typedef struct X86MemHandlers {
    void   *user;
    uint8_t (*read8)(void *user, uint32_t address);
    void    (*write8)(void *user, uint32_t address, uint8_t value);
    /* What read8 would give without its effects (a device's latches);
     * NULL: read8 has none. For debuggers. */
    uint8_t (*peek8)(void *user, uint32_t address);
} X86MemHandlers;

/* Told of every write to a protected page, before it is done; of a page
 * protected (its write pointer taken away); and of pages whose pointers a
 * map or unmap changed. */
typedef struct X86CodeObserver {
    void *user;
    void (*written)(void *user, uint32_t address, uint32_t size);
    void (*protected_page)(void *user, uint32_t page);
    void (*remapped)(void *user, uint32_t page, uint32_t count);
} X86CodeObserver;

/* Told of every access to a watched page's watched kind (X86_PAGE_WATCH_*), while it is made
 * (a write before it is done). */
typedef struct X86WatchObserver {
    void *user;
    void (*accessed)(void *user, uint32_t address, uint32_t size, bool write);
} X86WatchObserver;

enum {
    X86_PAGE_WATCH_READ  = 0x01,
    X86_PAGE_WATCH_WRITE = 0x02
};

typedef struct X86MemMap {
    uint8_t       **read;        /* page -> host pointer for the fast paths, or NULL */
    uint8_t       **write;
    uint8_t       **protected_write;   /* write pointer of a protected page not watched */
    uint8_t       **host_read;   /* page -> its memory, or NULL (a device) */
    uint8_t       **host_write;  /* page -> its memory when writable, or NULL */
    uint8_t        *code;        /* page -> 1 while protected (it holds decoded code) */
    uint8_t        *watch;       /* page -> X86_PAGE_WATCH_* */
    uint32_t        page_count;  /* pages covered by the tables */
    X86MemHandlers  handlers;
    X86CodeObserver observer;
    X86WatchObserver watcher;
} X86MemMap;

/* Makes an empty map covering `size` bytes from address 0 (rounded up to
 * whole pages). Every page starts unmapped. */
void x86_memmap_init(X86MemMap *map, uint32_t size);
void x86_memmap_fini(X86MemMap *map);

/* Maps [address, address + size) to host memory `host`; `address` and
 * `size` are multiples of X86_PAGE_SIZE. Read-only when `writable` is false.
 * Pages beyond the map are ignored. Protected pages are reported written. */
void x86_memmap_map(X86MemMap *map, uint32_t address, uint32_t size, uint8_t *host,
                    bool writable);

/* Sends the pages of [address, address + size) back to the slow handlers. */
void x86_memmap_unmap(X86MemMap *map, uint32_t address, uint32_t size);

/* Slow reads and writes of one byte at a physical address, used when a page
 * has no host pointer (and by tools that look at memory). */
uint8_t x86_memmap_read8(const X86MemMap *map, uint32_t address);
/* A read without effects on devices (debuggers). */
uint8_t x86_memmap_peek8(const X86MemMap *map, uint32_t address);
void    x86_memmap_write8(const X86MemMap *map, uint32_t address, uint8_t value);

/* Code pages. A protected ROM page has no write pointer to move aside, but
 * remapping it is still reported. */
void x86_memmap_protect(X86MemMap *map, uint32_t page);
void x86_memmap_unprotect(X86MemMap *map, uint32_t page);

CORE_INLINE bool x86_memmap_protected(const X86MemMap *map, uint32_t page)
{
    return page < map->page_count && map->code[page] != 0;
}

/* The accesses of page `page` the watcher hears of (X86_PAGE_WATCH_* bits; 0: none). Its fast
 * pointers change, as a remap does. */
void x86_memmap_watch(X86MemMap *map, uint32_t page, unsigned watch);

/* Host code wrote [address, address + size) of guest RAM directly (the
 * observer and the watcher hear of it as of a write). */
void x86_memmap_touch(const X86MemMap *map, uint32_t address, uint32_t size);

CORE_EXTERN_C_END

#endif /* EMU_X86_X86_MEM_H */
