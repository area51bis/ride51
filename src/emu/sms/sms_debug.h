/*
 * emu/sms/sms_debug.h - The Master System and the Game Gear as a debug target (17 §11
 * step 5, D-050, D-115).
 *
 * Implements the RIDE51 debug protocol's target over an SmsMachine, on the
 * Z80's common part (z80_debug.h: its registers, disassembly, the goals,
 * execution, memory, port and interrupt breakpoints): after the Z80's
 * registers, the memory control (MC, port 3Eh: written, the memory map
 * follows), the I/O control (IOC, 3Fh), the VDP's status (VDPS, read only)
 * and the enabled medium's banks (BANK0-2: written as its mapper's
 * registers; a slot without one refuses).
 * Spaces: memory as the CPU sees it (written where the CPU writes: the
 * RAM, a cartridge's RAM; a mapper's registers left alone), I/O ports (read
 * without effects, the VDP's FFh; written as an OUT), the 8 KB of RAM by
 * its own addresses (translated to and from C000h-DFFFh while it is on),
 * the VDP's 16 KB of VRAM, its CRAM (a byte a color; the Game Gear's two,
 * low first) and its 11 registers,
 * the PSG's 8 registers (two bytes each, low first: 0, 2, 4 the tones'
 * periods, 6 the noise, 1, 3, 5, 7 the volumes; written through its port),
 * the cartridge's RAM (its mapper's size), the cartridge's ROM by its
 * offsets (translated to and from where its mapper shows it while the
 * memory control shows the cartridge, but under a Game Gear's BIOS; its
 * code seen through 16 KB windows, D-110). Breakpoints on the RAM's bytes
 * meet them at both its addresses.
 *
 * Limitations: a Master System program never ends, so the target never
 * says ENDED.
 *
 * Ownership: borrows the machine. Thread-safety: none.
 */
#ifndef EMU_SMS_SMS_DEBUG_H
#define EMU_SMS_SMS_DEBUG_H

#include "emu/sms/sms_machine.h"
#include "emu/z80debug/z80_debug.h"

CORE_EXTERN_C_BEGIN

typedef struct SmsDebug SmsDebug;

SmsDebug *sms_debug_create(SmsMachine *machine);
/* Clears the breakpoints and watches it set. */
void      sms_debug_destroy(SmsDebug *debug);

const RdpTarget *sms_debug_target(SmsDebug *debug);

/* Address spaces. */
enum {
    SMS_SPACE_MEMORY,    /* what the CPU sees, 0000h-FFFFh */
    SMS_SPACE_IO,        /* ports: read as an IN would now, without effects; written as OUT */
    SMS_SPACE_RAM,       /* the RAM, 0000h-1FFFh */
    SMS_SPACE_VRAM,      /* the VDP's, 0000h-3FFFh */
    SMS_SPACE_CRAM,      /* its colors, 00h-1Fh */
    SMS_SPACE_VDP,       /* its registers 0-10 */
    SMS_SPACE_PSG,       /* the PSG's registers, two bytes each (0-0Fh) */
    SMS_SPACE_SRAM,      /* the cartridge's RAM (0 bytes without one) */
    SMS_SPACE_ROM        /* the cartridge's ROM by its offsets (0 bytes without one) */
};

/* Registers: the Z80's (Z80_DEBUG_REG_*), then the machine's. */
enum {
    SMS_REG_MC = Z80_DEBUG_REG_COUNT,
    SMS_REG_IOC,
    SMS_REG_VDPS,
    SMS_REG_BANK0,
    SMS_REG_BANK1,
    SMS_REG_BANK2,
    SMS_REG_COUNT
};

CORE_EXTERN_C_END

#endif /* EMU_SMS_SMS_DEBUG_H */
