/*
 * emu/c64/c64_disk_load.h - Fast load from the disk: the KERNAL's LOAD from the 1541 at once
 * (19 §8b).
 *
 * With fast load (c64_machine_set_fast_load), a LOAD from the drive's device of a program file
 * found on its disk (c64_disk_find_program; not the directory, "$") is answered past
 * SEARCHING FOR (F4C4h): the bytes put where LOAD puts them (compared under VERIFY, ST's bit 4
 * on a difference), AEh-AFh at their end, ST's EOI set; LOADING (or VERIFYING) printed by the
 * KERNAL (F4F0h), then out of LOAD as it leaves (F5A9h: carry clear, X and Y the end). The
 * drive itself sees nothing. A file not found loads on the true drive (which says so).
 */
#ifndef EMU_C64_C64_DISK_LOAD_H
#define EMU_C64_C64_DISK_LOAD_H

#include "emu/c64/c64_machine.h"

CORE_EXTERN_C_BEGIN

#define C64_TRAP_DISK_OPEN 0xF4C4u   /* LOAD from a serial device, past SEARCHING FOR */
#define C64_TRAP_DISK_DATA 0xF4F3u   /* its loop over the bytes */

/* Whether `pc` is one of the traps. */
bool c64_disk_trap_at(uint16_t pc);

/* At a trap's address (the KERNAL mapped): the file loaded at once, the CPU moved on. False
 * if it is not answered. */
bool c64_disk_trap(C64Machine *machine, uint16_t pc);

CORE_EXTERN_C_END

#endif /* EMU_C64_C64_DISK_LOAD_H */
