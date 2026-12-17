/*
 * emu/m68k/m68k_watch.h - What a debugger watches on a 68000 machine (D-050): the common
 * watches (emu_watch.h) over the 68000's 4096 pages of 4 KB, stopping it after the
 * instruction; its exceptions by their vector numbers (0-255: interrupts, traps, errors;
 * M68kBus.exception).
 *
 * A machine unmaps the pages holding watched memory (their accesses then reach its bus's
 * read and write) and calls m68k_watches_access from there.
 *
 * Thread-safety: none.
 */
#ifndef EMU_M68K_M68K_WATCH_H
#define EMU_M68K_M68K_WATCH_H

#include "emu/common/emu_watch.h"
#include "emu/m68k/m68k.h"

CORE_EXTERN_C_BEGIN

#define M68K_VECTOR_COUNT 256u

/* The watches of a machine around `c` (emu_watches_init). */
void m68k_watches_init(EmuWatches *watches, M68k *c);

/* An access the CPU makes on the bus (EMU_WATCH_READ or _WRITE, `flags` M68K_ACCESS_*):
 * its byte, or a word's two; reads of the program (its function code's) are not data. */
CORE_INLINE void m68k_watches_access(EmuWatches *watches, uint32_t address, unsigned flags,
                                     uint8_t access)
{
    unsigned fc = flags & M68K_ACCESS_FC;
    if (access == EMU_WATCH_READ &&
        (fc == M68K_FC_USER_PROGRAM || fc == M68K_FC_SUPER_PROGRAM)) {
        return;
    }
    if (flags & M68K_ACCESS_BYTE) {
        emu_watches_memory(watches, address, access, false);
    } else {
        emu_watches_memory(watches, address & ~1u, access, false);
        emu_watches_memory(watches, address | 1u, access, false);
    }
}

CORE_EXTERN_C_END

#endif /* EMU_M68K_M68K_WATCH_H */
