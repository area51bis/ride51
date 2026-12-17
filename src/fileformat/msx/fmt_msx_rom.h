/*
 * fileformat/msx/fmt_msx_rom.h - A program for the MSX's RAM as a
 * cartridge (16 §6, 14 §E: Z51's .rom).
 *
 * A 16 KB ROM at 4000h: its "AB" header, whose INIT (the BIOS's, as the
 * machine starts: page 1 the cartridge, page 3 the RAM) puts page 2 in
 * page 3's slot, copies the program to where it runs and jumps to its
 * start; the program after the copier. It holds FMT_MSX_ROM_MAX bytes of
 * program.
 *
 * A larger program is a 32 KB ROM at 4000h-BFFFh. Its INIT first puts
 * page 2 in the cartridge's slot (page 1's) and copies the ROM's page 2 to
 * the RAM at C000h: what the program has from C000h, then the bytes of
 * page 2's RAM the ROM's page 1 has no room for; then page 2 in the RAM's
 * slot, the ROM's page 1 copied to where the program runs, those bytes
 * after it, and the program's start. The RAM those bytes passed through
 * is past the program's end (its stack's). Its INIT first writes 1 to
 * 7000h: a MegaROM's (ASCII16) page 2 its bank 1 (a plain ROM ignores it).
 * Slots expanded into secondary ones are not handled (the cartridge and the
 * RAM in primary slots).
 *
 * With banks (Z51's bank { }) the cartridge is an ASCII16 MegaROM: the ROM
 * above as its banks 0 and 1, banks 2 and on after them, its size the
 * power of two that holds them (FMT_MSX_ROM_MEGA at least); the program
 * pages them in at 4000h (6000h). Or they are the MSX2 memory mapper's,
 * loaded by the cartridge (FmtMsxRomBanks),
 * its loader at the end of the ROM's page 1 (the program's room in it that
 * much less).
 *
 * Thread-safety: pure functions.
 */
#ifndef FILEFORMAT_MSX_FMT_MSX_ROM_H
#define FILEFORMAT_MSX_FMT_MSX_ROM_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define FMT_MSX_ROM_SIZE 0x4000u
#define FMT_MSX_ROM_CODE 0x30u     /* where the program is in the ROM */
#define FMT_MSX_ROM_MAX  (FMT_MSX_ROM_SIZE - FMT_MSX_ROM_CODE)
#define FMT_MSX_ROM_SIZE32 0x8000u
#define FMT_MSX_ROM_CODE32 0x60u   /* the program in the 32 KB one */
#define FMT_MSX_ROM_BANKS  62u     /* banks 2-63: 1 MB */
#define FMT_MSX_ROM_MEGA   0x20000u /* a MegaROM's least: up to 64 KB with few writes to its
                                     * mapper, emulators take a ROM for a plain one */

/* A MegaROM's banks from 2: bank[i] bank i + 2's 16 KB (NULL: none, FFh), `count` of them.
 * With `ram_first` (not 0) they are the MSX2 memory mapper's segments from it: the cartridge's
 * INIT loads each into its segment (ROM bank 2 + i into segment ram_first + i) before it
 * copies the program, through a routine it puts at C000h (page 1 the ROM's bank, page 2 the
 * segment: FEh), and leaves page 2 its segment 1 again. */
typedef struct FmtMsxRomBanks {
    const uint8_t *const *bank;
    unsigned count;
    uint8_t  ram_first;
} FmtMsxRomBanks;

/* The cartridge of `length` bytes of `code` that run at `load` (8000h or above: the RAM at
 * INIT), started at `entry`, up to `top` (the program's end and what passes through the RAM
 * past it: below the BIOS's work area): 16 KB, or 32 KB when it does not fit, with `banks`
 * (NULL: none) a MegaROM (`*size`); core_free them. NULL if the program does not fit, loads
 * under 8000h, or has more banks than FMT_MSX_ROM_BANKS. */
uint8_t *fmt_msx_rom_program(uint16_t load, uint16_t entry, const uint8_t *code, size_t length,
                             uint16_t top, const FmtMsxRomBanks *banks, size_t *size);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_MSX_FMT_MSX_ROM_H */
