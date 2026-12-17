/*
 * emu/w65816/w65816_watch.h - What a debugger watches on a 65816 machine (D-050): the common
 * watches (emu_watch.h) over the 65816's 4096 pages of 4 KB, stopping it after the
 * instruction; its interrupts by their vectors' addresses in bank 0 (BRK, COP, NMI, IRQ:
 * W65816Bus.interrupt).
 *
 * A machine unmaps the pages holding watched memory (their accesses then reach its bus's
 * read and write) and calls w65816_watches_access from there.
 *
 * Thread-safety: none.
 */
#ifndef EMU_W65816_W65816_WATCH_H
#define EMU_W65816_W65816_WATCH_H

#include "emu/common/emu_watch.h"
#include "emu/w65816/w65816.h"

CORE_EXTERN_C_BEGIN

#define W65816_VECTOR_COUNT 0x10000u   /* vectors are bank 0's addresses */

/* The watches of a machine around `c` (emu_watches_init). */
void w65816_watches_init(EmuWatches *watches, W65816 *c);

/* An access the CPU makes on the bus at the 24-bit `address` (EMU_WATCH_READ or _WRITE;
 * `rom`: not the RAM's byte there, emu_watches_memory): the reads of the instruction's own
 * bytes (at PBR:PC - 1 as each is fetched, at PBR:PC as an implied instruction's last cycle
 * reads it before an interrupt) are not data; every other read is, as the bus sees it. */
CORE_INLINE void w65816_watches_access(EmuWatches *watches, const W65816 *c, uint32_t address,
                                       uint8_t access, bool rom)
{
    if (access == EMU_WATCH_WRITE || (address >> 16) != c->r.pbr ||
        (uint16_t)(address - c->r.pc + 1u) > 1u) {
        emu_watches_memory(watches, address, access, rom);
    }
}

CORE_EXTERN_C_END

#endif /* EMU_W65816_W65816_WATCH_H */
