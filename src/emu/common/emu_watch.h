/*
 * emu/common/emu_watch.h - What a debugger watches on a machine (D-050), whatever its CPU:
 * accesses of memory by the CPU's addresses or by the RAM's bytes wherever they are paged,
 * ports, interrupts by their vectors.
 *
 * The machine says its CPU's pages (a shift and a count, at most EMU_WATCH_PAGES) and how to
 * ask its CPU to stop after the instruction. It calls emu_watches_memory, _port and _vector
 * from its bus (memory only on the CPU pages emu_watches_page says hold watched memory), and
 * emu_watches_map whenever its paging changes. A watch met asks the CPU to stop; the run
 * then reports it (emu_watches_hit).
 *
 * Ownership: the watches own a copy of their list. Thread-safety: none.
 */
#ifndef EMU_COMMON_EMU_WATCH_H
#define EMU_COMMON_EMU_WATCH_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define EMU_WATCH_PAGES 4096u    /* a CPU's pages, at most (the 65816's 4 KB pages) */

typedef enum EmuWatchKind {
    EMU_WATCH_MEMORY,      /* CPU addresses first..last */
    EMU_WATCH_BANK,        /* RAM bytes (the machine's numbering), first..last */
    EMU_WATCH_PORT,        /* ports first..last; below 100h by the port's low byte */
    EMU_WATCH_INTERRUPT    /* vectors first..last (the CPU's numbering) */
} EmuWatchKind;

#define EMU_WATCH_READ  0x01u   /* memory reads (not opcode fetches), port reads */
#define EMU_WATCH_WRITE 0x02u   /* memory writes, port writes */

/* RAM byte of a CPU page not holding RAM (emu_watches_map). */
#define EMU_NO_RAM UINT32_MAX

typedef struct EmuWatch {
    uint8_t  kind;         /* EmuWatchKind */
    uint8_t  access;       /* MEMORY, BANK, PORT: EMU_WATCH_READ / _WRITE */
    uint32_t first, last;
} EmuWatch;

typedef struct EmuWatches {
    EmuWatch *list;
    unsigned  count;
    unsigned  page_shift, page_count;   /* the CPU's pages */
    void    (*stop)(void *cpu);         /* asks the CPU to stop after the instruction */
    void     *cpu;
    uint32_t  ram_at[EMU_WATCH_PAGES];  /* each CPU page's first RAM byte, or EMU_NO_RAM */
    uint32_t  ram_mask;                 /* a RAM smaller than a page seen again in it (its
                                         * size - 1); UINT32_MAX by default */
    uint32_t  pages[EMU_WATCH_PAGES / 32u];   /* bit n: CPU page n holds watched memory */
    bool      ports, interrupts;        /* some of them are watched */
    bool      hit;                      /* one was met since emu_watches_rearm */
    unsigned  index;                    /* which */
} EmuWatches;

/* Empty, every page without RAM; the CPU's `page_count` pages of 1 << `page_shift` bytes. */
void emu_watches_init(EmuWatches *watches, unsigned page_shift, unsigned page_count,
                      void (*stop)(void *cpu), void *cpu);
void emu_watches_fini(EmuWatches *watches);

/* The list (copied; none: count 0). */
void emu_watches_set(EmuWatches *watches, const EmuWatch *list, unsigned count);

/* Where the RAM is paged now: each CPU page's first RAM byte (EMU_NO_RAM), page_count of
 * them. */
void emu_watches_map(EmuWatches *watches, const uint32_t *ram_at);

/* Whether CPU page `page` holds watched memory. */
CORE_INLINE bool emu_watches_watched(const EmuWatches *watches, uint32_t page)
{
    return (watches->pages[page >> 5] >> (page & 31u)) & 1u;
}

/* Whether `address`'s page holds watched memory. */
CORE_INLINE bool emu_watches_page(const EmuWatches *watches, uint32_t address)
{
    return emu_watches_watched(watches, address >> watches->page_shift);
}

/* Accesses: memory read or written (`access`; `rom`: a read of a ROM paged over the RAM,
 * which is not the RAM's byte), a port read or written, an interrupt by its vector. */
void emu_watches_memory(EmuWatches *watches, uint32_t address, uint8_t access, bool rom);
void emu_watches_port(EmuWatches *watches, uint32_t port, uint8_t access);
void emu_watches_vector(EmuWatches *watches, uint32_t vector);

/* A new run: none met yet. */
CORE_INLINE void emu_watches_rearm(EmuWatches *watches)
{
    watches->hit = false;
}

/* The watch met since the last rearm (false if none). */
bool emu_watches_hit(const EmuWatches *watches, unsigned *index);

CORE_EXTERN_C_END

#endif /* EMU_COMMON_EMU_WATCH_H */
