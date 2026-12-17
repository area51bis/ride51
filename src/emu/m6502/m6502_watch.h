/*
 * emu/m6502/m6502_watch.h - What a debugger watches on a 6502 machine (D-050): the common
 * watches (emu_watch.h) over the 6502's 32 pages of 2 KB, stopping it after the
 * instruction; its interrupts by their vectors' addresses (an NMI FFFAh, an IRQ and a BRK
 * FFFEh: M6502Bus.interrupt).
 *
 * A machine unmaps the pages holding watched memory (their accesses then reach its bus's
 * read and write) and calls m6502_watches_access from there.
 *
 * Thread-safety: none.
 */
#ifndef EMU_M6502_M6502_WATCH_H
#define EMU_M6502_M6502_WATCH_H

#include "emu/common/emu_watch.h"
#include "emu/m6502/m6502.h"

CORE_EXTERN_C_BEGIN

#define M6502_VECTOR_COUNT 0x10000u   /* vectors are addresses */

/* The watches of a machine around `c` (emu_watches_init). */
void m6502_watches_init(EmuWatches *watches, M6502 *c);

/* An access the CPU makes on the bus at `address` (EMU_WATCH_READ or _WRITE; `rom`: not the
 * RAM's byte there, emu_watches_memory): the reads of the instruction's own bytes (at PC - 1
 * as it is fetched, at PC as an implied instruction's second cycle reads it) are not data;
 * every other read is, a dummy one too, as the bus sees it. */
CORE_INLINE void m6502_watches_access(EmuWatches *watches, const M6502 *c, uint16_t address,
                                      uint8_t access, bool rom)
{
    if (access == EMU_WATCH_WRITE || (uint16_t)(address - c->r.pc + 1u) > 1u) {
        emu_watches_memory(watches, address, access, rom);
    }
}

CORE_EXTERN_C_END

#endif /* EMU_M6502_M6502_WATCH_H */
