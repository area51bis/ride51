/*
 * fileformat/sms/fmt_sms_rom.h - Master System cartridges (17 §6, 14 §E: Z51's .sms): the
 * header the export BIOS checks, a program that runs from the ROM, and a RAM program with the
 * code that copies it there.
 *
 * The header ("TMR SEGA" at 7FF0h, 3FF0h or 1FF0h, SMS Power's "ROM header"): its checksum is
 * the sum of the ROM's bytes under the header and from 8000h (the export BIOS's), its last byte
 * the region (high nibble: 4, an export SMS; 7, an international Game Gear) and the size (low
 * nibble). A cartridge made here is 32 KB, the header at 7FF0h, and its banks after it (16 KB
 * each, from bank 2 at 8000h, which the Sega mapper pages in), its size a power of two up to
 * 1 MB.
 *
 * Thread-safety: pure functions.
 */
#ifndef FILEFORMAT_SMS_FMT_SMS_ROM_H
#define FILEFORMAT_SMS_FMT_SMS_ROM_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define FMT_SMS_ROM_HEADER  0x7FF0u   /* the header's place in a cartridge made here */
#define FMT_SMS_ROM_SIZE    0x8000u   /* a cartridge made here without banks */
#define FMT_SMS_ROM_BANK    0x4000u   /* a bank's bytes */
#define FMT_SMS_ROM_BANKS   62u       /* the most banks after the first 32 KB (1 MB) */
#define FMT_SMS_ROM_CODE    0x0069u   /* a RAM program's place in its cartridge (after the
                                         vectors) */
#define FMT_SMS_ROM_STACK   0x0100u   /* the RAM a RAM program leaves for its stack */

/* The header's regions: an export Master System, an international Game Gear */
#define FMT_SMS_ROM_REGION_SMS 0x40u
#define FMT_SMS_ROM_REGION_GG  0x70u

/* The export BIOS's checksum of a ROM whose header is at `header`. */
uint16_t fmt_sms_rom_checksum(const uint8_t *rom, size_t size, size_t header);

/* The banks after the first 32 KB: bank[i] is bank 2 + i (16 KB; NULL, an empty one: FFh). */
typedef struct FmtSmsRomBanks {
    const uint8_t *const *bank;
    unsigned              count;   /* at most FMT_SMS_ROM_BANKS */
} FmtSmsRomBanks;

/* A cartridge of `length` bytes from 0000h of `code` (a program that runs from the ROM: its
 * vectors its own), the header after them, of `region` (FMT_SMS_ROM_REGION_*), then `banks`
 * (NULL: none); NULL if they reach the header. `*size` its size; core_free it. */
uint8_t *fmt_sms_rom_image(const uint8_t *code, size_t length, unsigned region,
                           const FmtSmsRomBanks *banks, size_t *size);

/* A cartridge of `region` whose code at 0000h copies `length` bytes of `code` to `load` (the
 * RAM: C000h or above) and jumps to `entry`; at 0038h a jump to `irq`, at 0066h to `nmi` (the
 * program's handlers; 0: none, the Game Gear's). NULL if it does not fit in the RAM with
 * FMT_SMS_ROM_STACK bytes above it, or in the cartridge under its header. */
uint8_t *fmt_sms_rom_program(uint16_t load, uint16_t entry, uint16_t irq, uint16_t nmi,
                             const uint8_t *code, size_t length, unsigned region, size_t *size);

CORE_EXTERN_C_END

#endif /* FILEFORMAT_SMS_FMT_SMS_ROM_H */
