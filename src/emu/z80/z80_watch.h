/*
 * emu/z80/z80_watch.h - What a debugger watches on a Z80 machine (D-050):
 * accesses of memory by the CPU's addresses or by the RAM's bytes wherever
 * they are paged, ports, interrupts.
 *
 * The machine calls z80_watches_memory, _port and _vector from its bus
 * (memory only on the CPU pages `pages` says hold watched memory), and
 * z80_watches_map whenever its paging changes. A watch met asks the CPU
 * to stop after the instruction (z80_request_stop); the run then reports
 * it (z80_watches_hit).
 *
 * Ownership: the watches own a copy of their list. Thread-safety: none.
 */
#ifndef EMU_Z80_Z80_WATCH_H
#define EMU_Z80_Z80_WATCH_H

#include "emu/z80/z80.h"

CORE_EXTERN_C_BEGIN

typedef enum Z80WatchKind {
    Z80_WATCH_MEMORY,      /* CPU addresses first..last */
    Z80_WATCH_BANK,        /* RAM bytes (the machine's numbering), first..last */
    Z80_WATCH_PORT,        /* ports first..last; below 100h by the port's low byte */
    Z80_WATCH_INTERRUPT    /* vectors first..last (below) */
} Z80WatchKind;

#define Z80_WATCH_READ  0x01u   /* memory reads (not opcode fetches), IN */
#define Z80_WATCH_WRITE 0x02u   /* memory writes, OUT */

/* An interrupt's vector, as watched: RST n and the maskable interrupt in
 * IM 0 (the RST on the bus) and IM 1 (38h) by their address; in IM 2,
 * 100h + the data bus's byte. */
#define Z80_VECTOR_IM2 0x100u

/* RAM byte of a CPU page not holding RAM (z80_watches_map). */
#define Z80_NO_RAM UINT32_MAX

typedef struct Z80Watch {
    uint8_t  kind;         /* Z80WatchKind */
    uint8_t  access;       /* MEMORY, BANK, PORT: Z80_WATCH_READ / _WRITE */
    uint32_t first, last;
} Z80Watch;

typedef struct Z80Watches {
    Z80Watch *list;
    unsigned  count;
    uint32_t  ram_at[Z80_PAGE_COUNT];   /* each CPU page's first RAM byte, or Z80_NO_RAM */
    uint8_t   pages;                    /* bit n: CPU page n holds watched memory */
    bool      ports, interrupts;        /* some of them are watched */
    bool      hit;                      /* one was met since z80_watches_rearm */
    unsigned  index;                    /* which */
} Z80Watches;

/* Empty, every page without RAM. */
void z80_watches_init(Z80Watches *watches);
void z80_watches_fini(Z80Watches *watches);

/* The list (copied; none: count 0). */
void z80_watches_set(Z80Watches *watches, const Z80Watch *list, unsigned count);

/* Where the RAM is paged now: each CPU page's first RAM byte (Z80_NO_RAM). */
void z80_watches_map(Z80Watches *watches, const uint32_t ram_at[Z80_PAGE_COUNT]);

/* Whether `address`'s page holds watched memory. */
CORE_INLINE bool z80_watches_page(const Z80Watches *watches, uint16_t address)
{
    return (watches->pages >> (address >> Z80_PAGE_SHIFT)) & 1u;
}

/* Accesses: memory read or written (`access`; `rom`: a read of a ROM
 * paged over the RAM, which is not the RAM's byte), a port by IN or OUT,
 * an interrupt by its vector. */
void z80_watches_memory(Z80Watches *watches, Z80 *z, uint16_t address, uint8_t access,
                        bool rom);
void z80_watches_port(Z80Watches *watches, Z80 *z, uint16_t port, uint8_t access);
void z80_watches_vector(Z80Watches *watches, Z80 *z, uint32_t vector);

/* A new run: none met yet. */
CORE_INLINE void z80_watches_rearm(Z80Watches *watches)
{
    watches->hit = false;
}

/* The watch met since the last rearm (false if none). */
bool z80_watches_hit(const Z80Watches *watches, unsigned *index);

CORE_EXTERN_C_END

#endif /* EMU_Z80_Z80_WATCH_H */
