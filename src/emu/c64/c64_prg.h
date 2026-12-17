/*
 * emu/c64/c64_prg.h - PRG files put in memory as LOAD puts them (19 §6).
 *
 * A PRG file is its load address (two bytes, low first) and the bytes
 * that go there. c64_prg_put copies them into RAM and sets the pointers
 * LOAD sets: the end in AEh-AFh and, as the KERNAL's LOAD leaves BASIC
 * after a load to 0801h, its variables' start (2Dh-2Eh), arrays' (2Fh-30h)
 * and strings' end (31h-32h). c64_type puts keys in the KERNAL's keyboard
 * buffer (0277h, its count at C6h), as typed: RUN after a BASIC program.
 */
#ifndef EMU_C64_C64_PRG_H
#define EMU_C64_C64_PRG_H

#include "emu/c64/c64_machine.h"

CORE_EXTERN_C_BEGIN

#define C64_BASIC_START 0x0801u
#define C64_WAIT_KEY    0xE5CDu   /* the KERNAL's loop waiting for a key (901227-03) */
#define C64_KEY_BUFFER  10u

/* The file `data` (`size` bytes) in RAM; its first and past-the-last addresses. False if it
 * has no byte to load or runs past FFFFh. */
bool c64_prg_put(C64Machine *machine, const uint8_t *data, size_t size, uint16_t *start,
                 uint16_t *end);

/* PETSCII codes put in the keyboard buffer: at most its 10, a RETURN the last; how many. The
 * rest typed once these are read (c64_typed_waiting 0) and BASIC waits again. */
size_t c64_type(C64Machine *machine, const char *codes);

/* The keys typed that the KERNAL has not read yet. */
unsigned c64_typed_waiting(const C64Machine *machine);

CORE_EXTERN_C_END

#endif /* EMU_C64_C64_PRG_H */
