/*
 * emu/sm83/sm83_watch.h - What a debugger watches on an SM83 machine (D-050): the common
 * watches (emu_watch.h) over the SM83's 16 pages of 4 KB, stopping it after the
 * instruction; its interrupts by their vectors' addresses (40h-60h, 0000h a dispatch
 * cancelled: Sm83Bus.interrupt).
 *
 * A machine unmaps the pages holding watched memory (their accesses then reach its bus's
 * read and write) and calls sm83_watches_access from there.
 *
 * Thread-safety: none.
 */
#ifndef EMU_SM83_SM83_WATCH_H
#define EMU_SM83_SM83_WATCH_H

#include "emu/common/emu_watch.h"
#include "emu/sm83/sm83.h"

CORE_EXTERN_C_BEGIN

#define SM83_VECTOR_COUNT 0x100u   /* vectors are addresses, below 100h */

/* The watches of a machine around `c` (emu_watches_init). */
void sm83_watches_init(EmuWatches *watches, Sm83 *c);

/* An access the CPU makes on the bus at `address` (EMU_WATCH_READ or _WRITE; `rom`: not the
 * RAM's byte there, emu_watches_memory): the reads of the instruction's own bytes (at PC, as
 * the CPU fetches each one before it moves PC on) are not data; every other read is. */
CORE_INLINE void sm83_watches_access(EmuWatches *watches, const Sm83 *c, uint16_t address,
                                     uint8_t access, bool rom)
{
    if (access == EMU_WATCH_WRITE || address != c->r.pc) {
        emu_watches_memory(watches, address, access, rom);
    }
}

CORE_EXTERN_C_END

#endif /* EMU_SM83_SM83_WATCH_H */
