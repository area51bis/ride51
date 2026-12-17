/*
 * emu/common/emu_watch.c - What a debugger watches (see emu_watch.h).
 */
#include "emu/common/emu_watch.h"

#include "core/alloc.h"
#include "core/assert.h"

#include <string.h>

void emu_watches_init(EmuWatches *w, unsigned page_shift, unsigned page_count,
                      void (*stop)(void *cpu), void *cpu)
{
    unsigned page;
    CORE_ASSERT(page_count <= EMU_WATCH_PAGES);
    memset(w, 0, sizeof *w);
    w->page_shift = page_shift;
    w->page_count = page_count;
    w->stop = stop;
    w->cpu = cpu;
    w->ram_mask = UINT32_MAX;
    for (page = 0; page < EMU_WATCH_PAGES; page++) {
        w->ram_at[page] = EMU_NO_RAM;
    }
}

void emu_watches_fini(EmuWatches *w)
{
    core_free(w->list);
    w->list = NULL;
    w->count = 0;
}

/* The CPU pages holding watched memory, as the paging is now. */
static void find_pages(EmuWatches *w)
{
    uint32_t size = 1u << w->page_shift;
    unsigned i, page;
    memset(w->pages, 0, sizeof w->pages);
    for (i = 0; i < w->count; i++) {
        const EmuWatch *x = &w->list[i];
        for (page = 0; page < w->page_count; page++) {
            uint32_t start = page * size;
            if (x->kind == EMU_WATCH_BANK && w->ram_at[page] != EMU_NO_RAM) {
                start = w->ram_at[page];
            } else if (x->kind != EMU_WATCH_MEMORY) {
                continue;
            }
            if (x->first <= start + size - 1u && x->last >= start) {
                w->pages[page >> 5] |= 1u << (page & 31u);
            }
        }
    }
}

void emu_watches_set(EmuWatches *w, const EmuWatch *list, unsigned count)
{
    unsigned i;
    core_free(w->list);
    w->list = count ? (EmuWatch *)core_alloc(count * sizeof *list) : NULL;
    if (count) {
        memcpy(w->list, list, count * sizeof *list);
    }
    w->count = count;
    w->ports = w->interrupts = false;
    for (i = 0; i < count; i++) {
        w->ports = w->ports || list[i].kind == EMU_WATCH_PORT;
        w->interrupts = w->interrupts || list[i].kind == EMU_WATCH_INTERRUPT;
    }
    find_pages(w);
}

void emu_watches_map(EmuWatches *w, const uint32_t *ram_at)
{
    memcpy(w->ram_at, ram_at, w->page_count * sizeof *ram_at);
    find_pages(w);
}

/* Met watch `i`: the run stops after this instruction. */
static void met(EmuWatches *w, unsigned i)
{
    if (!w->hit) {
        w->hit = true;
        w->index = i;
        w->stop(w->cpu);
    }
}

void emu_watches_memory(EmuWatches *w, uint32_t address, uint8_t access, bool rom)
{
    uint32_t page_ram = w->ram_at[address >> w->page_shift];
    uint32_t mask = (1u << w->page_shift) - 1u;
    uint32_t ram = page_ram == EMU_NO_RAM || rom ? EMU_NO_RAM
                                                 : (page_ram + (address & mask)) & w->ram_mask;
    unsigned i;
    for (i = 0; i < w->count; i++) {
        const EmuWatch *x = &w->list[i];
        uint32_t at = x->kind == EMU_WATCH_MEMORY ? address
                      : x->kind == EMU_WATCH_BANK ? ram
                                                  : EMU_NO_RAM;
        if ((x->access & access) && at != EMU_NO_RAM && at >= x->first && at <= x->last) {
            met(w, i);
        }
    }
}

void emu_watches_port(EmuWatches *w, uint32_t port, uint8_t access)
{
    unsigned i;
    for (i = 0; i < w->count; i++) {
        const EmuWatch *x = &w->list[i];
        uint32_t at = x->last < 0x100u ? (port & 0xFFu) : port;
        if (x->kind == EMU_WATCH_PORT && (x->access & access) && at >= x->first &&
            at <= x->last) {
            met(w, i);
        }
    }
}

void emu_watches_vector(EmuWatches *w, uint32_t vector)
{
    unsigned i;
    for (i = 0; i < w->count; i++) {
        const EmuWatch *x = &w->list[i];
        if (x->kind == EMU_WATCH_INTERRUPT && vector >= x->first && vector <= x->last) {
            met(w, i);
        }
    }
}

bool emu_watches_hit(const EmuWatches *w, unsigned *index)
{
    *index = w->index;
    return w->hit;
}
