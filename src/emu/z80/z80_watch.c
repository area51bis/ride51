/*
 * emu/z80/z80_watch.c - What a debugger watches (see z80_watch.h).
 */
#include "emu/z80/z80_watch.h"

#include "core/alloc.h"

#include <string.h>

void z80_watches_init(Z80Watches *w)
{
    unsigned page;
    memset(w, 0, sizeof *w);
    for (page = 0; page < Z80_PAGE_COUNT; page++) {
        w->ram_at[page] = Z80_NO_RAM;
    }
}

void z80_watches_fini(Z80Watches *w)
{
    core_free(w->list);
    w->list = NULL;
    w->count = 0;
}

/* The CPU pages holding watched memory, as the paging is now. */
static void find_pages(Z80Watches *w)
{
    unsigned i, page;
    w->pages = 0;
    for (i = 0; i < w->count; i++) {
        const Z80Watch *x = &w->list[i];
        for (page = 0; page < Z80_PAGE_COUNT; page++) {
            uint32_t start = page * Z80_PAGE_SIZE;
            if (x->kind == Z80_WATCH_BANK && w->ram_at[page] != Z80_NO_RAM) {
                start = w->ram_at[page];
            } else if (x->kind != Z80_WATCH_MEMORY) {
                continue;
            }
            if (x->first <= start + Z80_PAGE_SIZE - 1u && x->last >= start) {
                w->pages |= (uint8_t)(1u << page);
            }
        }
    }
}

void z80_watches_set(Z80Watches *w, const Z80Watch *list, unsigned count)
{
    unsigned i;
    core_free(w->list);
    w->list = count ? (Z80Watch *)core_alloc(count * sizeof *list) : NULL;
    if (count) {
        memcpy(w->list, list, count * sizeof *list);
    }
    w->count = count;
    w->ports = w->interrupts = false;
    for (i = 0; i < count; i++) {
        w->ports = w->ports || list[i].kind == Z80_WATCH_PORT;
        w->interrupts = w->interrupts || list[i].kind == Z80_WATCH_INTERRUPT;
    }
    find_pages(w);
}

void z80_watches_map(Z80Watches *w, const uint32_t ram_at[Z80_PAGE_COUNT])
{
    memcpy(w->ram_at, ram_at, sizeof w->ram_at);
    find_pages(w);
}

/* Met watch `i`: the run stops after this instruction. */
static void met(Z80Watches *w, Z80 *z, unsigned i)
{
    if (!w->hit) {
        w->hit = true;
        w->index = i;
        z80_request_stop(z);
    }
}

void z80_watches_memory(Z80Watches *w, Z80 *z, uint16_t address, uint8_t access, bool rom)
{
    uint32_t page_ram = w->ram_at[address >> Z80_PAGE_SHIFT];
    uint32_t ram = page_ram == Z80_NO_RAM || rom ? Z80_NO_RAM
                                                 : page_ram + (address & Z80_PAGE_MASK);
    unsigned i;
    for (i = 0; i < w->count; i++) {
        const Z80Watch *x = &w->list[i];
        uint32_t at = x->kind == Z80_WATCH_MEMORY ? address
                      : x->kind == Z80_WATCH_BANK ? ram
                                                  : Z80_NO_RAM;
        if ((x->access & access) && at != Z80_NO_RAM && at >= x->first && at <= x->last) {
            met(w, z, i);
        }
    }
}

void z80_watches_port(Z80Watches *w, Z80 *z, uint16_t port, uint8_t access)
{
    unsigned i;
    for (i = 0; i < w->count; i++) {
        const Z80Watch *x = &w->list[i];
        uint32_t at = x->last < 0x100u ? (port & 0xFFu) : port;
        if (x->kind == Z80_WATCH_PORT && (x->access & access) && at >= x->first && at <= x->last) {
            met(w, z, i);
        }
    }
}

void z80_watches_vector(Z80Watches *w, Z80 *z, uint32_t vector)
{
    unsigned i;
    for (i = 0; i < w->count; i++) {
        const Z80Watch *x = &w->list[i];
        if (x->kind == Z80_WATCH_INTERRUPT && vector >= x->first && vector <= x->last) {
            met(w, z, i);
        }
    }
}

bool z80_watches_hit(const Z80Watches *w, unsigned *index)
{
    *index = w->index;
    return w->hit;
}
