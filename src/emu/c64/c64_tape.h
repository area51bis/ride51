/*
 * emu/c64/c64_tape.h - Fast load and save: the KERNAL's tape blocks at once (19 §8a).
 *
 * With fast load (c64_machine_set_fast_load) the KERNAL's (901227-03) reads and writes of
 * a tape block are answered at once:
 * - a header's read (the JSR to F841h at F72Fh) and LOAD's data's (to F84Ah at F5A5h): the
 *   next block of the KERNAL's on the tape (tape_c64_read_block) put where the KERNAL puts
 *   it (compared under VERIFY), its status as the KERNAL leaves it (short or long block,
 *   checksum, a VERIFY's difference), the tape moved past both copies; with PLAY down and
 *   RECORD up. A block that is not the KERNAL's (a fast loader's) plays as a signal.
 * - a header's write (the JSR to F86Bh at F7BEh) and SAVE's data's (to F867h at F67Ch): the
 *   block from C1h-C2h to AEh-AFh written at the tape's end as the KERNAL writes it (its
 *   leader 256 shorts for each of ABh's), with RECORD down.
 * Each leaves the motor stopped and held as the KERNAL does (C0h not 0, so the IRQ does not
 * run it while PLAY is down), the CPU after the JSR with carry clear.
 */
#ifndef EMU_C64_C64_TAPE_H
#define EMU_C64_C64_TAPE_H

#include "emu/c64/c64_machine.h"

CORE_EXTERN_C_BEGIN

#define C64_TRAP_HEADER    0xF72Fu   /* the KERNAL's JSR reading a header */
#define C64_TRAP_DATA      0xF5A5u   /* LOAD's JSR reading the data */
#define C64_TRAP_WRITE_HEADER 0xF7BEu   /* the JSR writing a header */
#define C64_TRAP_WRITE_DATA 0xF67Cu  /* SAVE's JSR writing the data */
#define C64_FOUND_WAIT     0xE4E0u   /* the KERNAL's pause after FOUND ... */
#define C64_FOUND_WAIT_END 0xE4EBu   /* ... (up to 8.5 s, or a key of RUN/STOP's row) */

/* Whether `pc` is one of the traps. */
bool c64_tape_trap_at(uint16_t pc);

/* At a trap's address (the KERNAL mapped): the block read or written at once, the CPU after
 * the JSR. False if it is not answered (no tape, the buttons not so, no block of the
 * KERNAL's to read there). */
bool c64_tape_trap(C64Machine *machine, uint16_t pc);

CORE_EXTERN_C_END

#endif /* EMU_C64_C64_TAPE_H */
