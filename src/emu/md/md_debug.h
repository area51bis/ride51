/*
 * emu/md/md_debug.h - The Mega Drive as a debug target (21 §10 step 7, D-050, D-149).
 *
 * Implements the RIDE51 debug protocol's target over an MdMachine, on the 68000's common
 * part (m68k_debug.h: its registers, disassembly, the goals, execution, memory and
 * exception breakpoints): after the 68000's registers, the VDP's mode registers (MODE1-4:
 * registers 0, 1, 11 and 12, written as the control port writes them) and the counters
 * (CYCLE: master cycles since the machine was made, FRAME, LINE: the line of the frame;
 * read only).
 * Spaces: memory as the 68000 sees it (24 bits; read without effects: the I/O as FFh;
 * written where the CPU writes memory: the work RAM, the SRAM, the Z80's RAM, and the ROM,
 * which a debugger may patch), the work RAM's 64 KB by its own addresses, the ROM and the
 * SRAM by their offsets (the ROM translated to and from the 68000's addresses as Sega's
 * mapper shows it now, in 512 KB windows), VRAM (64 KB), CRAM (128 bytes, each color high
 * byte first), VSRAM (80 bytes, the same), the Z80's 8 KB of RAM and what the Z80 sees
 * (md_z80_peek, md_z80_poke); the VDP's written as its data port writes them. Breakpoints
 * on the work RAM's bytes meet them in each of its mirrors (E00000h-FFFFFFh).
 *
 * The Z80 is the second CPU (z80_debug.h; rdp.h's several CPUs): its registers after the
 * machine's, its view, its code in the space "z80"; its breakpoints are its marks, a stop
 * at one selects it, its step is one instruction of its own while the machine runs, and
 * while it is held in reset or without its bus it is stepped as a HALT is.
 *
 * Limitations: a Mega Drive program never ends, so the target never says ENDED. Pending:
 * breakpoints on the Z80's memory accesses.
 *
 * Ownership: borrows the machine. Thread-safety: none.
 */
#ifndef EMU_MD_MD_DEBUG_H
#define EMU_MD_MD_DEBUG_H

#include "emu/m68kdebug/m68k_debug.h"
#include "emu/md/md_machine.h"
#include "emu/z80debug/z80_debug.h"

CORE_EXTERN_C_BEGIN

typedef struct MdDebug MdDebug;

MdDebug *md_debug_create(MdMachine *machine);
/* Clears the breakpoints and watches it set. */
void     md_debug_destroy(MdDebug *debug);

const RdpTarget *md_debug_target(MdDebug *debug);

/* Address spaces. */
enum {
    MD_SPACE_MEMORY,   /* what the 68000 sees, 000000h-FFFFFFh */
    MD_SPACE_WRAM,     /* the work RAM, 0000h-FFFFh */
    MD_SPACE_ROM,      /* the cartridge's ROM by its offset */
    MD_SPACE_SRAM,     /* the cartridge's SRAM (0 bytes without one) */
    MD_SPACE_VRAM,     /* 0000h-FFFFh */
    MD_SPACE_CRAM,     /* 00h-7Fh */
    MD_SPACE_VSRAM,    /* 00h-4Fh */
    MD_SPACE_ZRAM,     /* the Z80's RAM, 0000h-1FFFh */
    MD_SPACE_Z80       /* what the Z80 sees, 0000h-FFFFh: CPU 1's code */
};

/* Registers: the 68000's (M68K_DEBUG_REG_*), the machine's, the Z80's (Z80_DEBUG_REG_*
 * from MD_REG_Z80). */
enum {
    MD_REG_MODE1 = M68K_DEBUG_REG_COUNT,
    MD_REG_MODE2,
    MD_REG_MODE3,
    MD_REG_MODE4,
    MD_REG_CYCLE,
    MD_REG_FRAME,
    MD_REG_LINE,
    MD_REG_Z80,
    MD_REG_COUNT = MD_REG_Z80 + Z80_DEBUG_REG_COUNT
};

CORE_EXTERN_C_END

#endif /* EMU_MD_MD_DEBUG_H */
