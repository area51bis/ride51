/*
 * emu/z80/z80_watch.h - What a debugger watches on a Z80 machine (D-050): the common watches
 * (emu_watch.h) over the Z80's four 16 KB pages, stopping it after the instruction, and the
 * Z80's interrupts numbered as vectors.
 *
 * Thread-safety: none.
 */
#ifndef EMU_Z80_Z80_WATCH_H
#define EMU_Z80_Z80_WATCH_H

#include "emu/common/emu_watch.h"
#include "emu/z80/z80.h"

CORE_EXTERN_C_BEGIN

/* An interrupt's vector, as watched: RST n and the maskable interrupt in IM 0 (the RST on the
 * bus) and IM 1 (38h) by their address; in IM 2, 100h + the data bus's byte. */
#define Z80_VECTOR_IM2   0x100u
#define Z80_VECTOR_COUNT (Z80_VECTOR_IM2 + 0x100u)

/* The watches of a machine around `z` (emu_watches_init). */
void z80_watches_init(EmuWatches *watches, Z80 *z);

/* The maskable interrupt's vector as the Z80 takes it now with FFh on the bus. */
CORE_INLINE uint32_t z80_watches_int_vector(const Z80 *z)
{
    return z->r.im == 2 ? Z80_VECTOR_IM2 + 0xFFu : 0x38u;
}

CORE_EXTERN_C_END

#endif /* EMU_Z80_Z80_WATCH_H */
