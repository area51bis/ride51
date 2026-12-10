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
 * is past the program's end (its stack's). Slots expanded into secondary
 * ones are not handled (the cartridge and the RAM in primary slots).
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

/* The cartridge of `length` bytes of `code` that run at `load` (8000h or above: the RAM at
 * INIT), started at `entry`, up to `top` (the program's end and what passes through the RAM
 * past it: below the BIOS's work area): 16 KB, or 32 KB when it does not fit (`*size`);
 * core_free them. NULL if the program does not fit or loads under 8000h. */
uint8_t *fmt_msx_rom_program(uint16_t load, uint16_t entry, const uint8_t *code, size_t length,
                             uint16_t top, size_t *size);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_MSX_FMT_MSX_ROM_H */
