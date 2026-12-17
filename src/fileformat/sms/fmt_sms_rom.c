/*
 * fileformat/sms/fmt_sms_rom.c - Master System cartridges (see fmt_sms_rom.h).
 */
#include "fileformat/sms/fmt_sms_rom.h"

#include "core/alloc.h"
#include "core/bytes.h"

#include <string.h>

#define RAM_FROM   0xC000u
#define RAM_END    0xE000u     /* (above it the RAM again, the mapper's registers at its end) */

/* 0000h: di / ld hl,code / ld de,load / ld bc,length / ldir / jp entry */
static const uint8_t COPIER[] = { 0xF3, 0x21, 0x00, 0x00, 0x11, 0x00, 0x00, 0x01,
                                  0x00, 0x00, 0xED, 0xB0, 0xC3, 0x00, 0x00 };
#define AT_CODE   2u
#define AT_LOAD   5u
#define AT_LENGTH 8u
#define AT_ENTRY  13u
#define JP        0xC3u

uint16_t fmt_sms_rom_checksum(const uint8_t *rom, size_t size, size_t header)
{
    unsigned sum = 0;
    size_t a;
    for (a = 0; a < CORE_MIN(size, header); a++) {
        sum += rom[a];
    }
    for (a = 0x8000u; a < size; a++) {
        sum += rom[a];
    }
    return (uint16_t)sum;
}

/* The header's size codes, from 32 KB (Ch) doubling to 1 MB (2) */
static const uint8_t SIZE_CODES[] = { 0x0C, 0x0E, 0x0F, 0x00, 0x01, 0x02 };

/* A cartridge (filled with FFh) of 32 KB and `banks`, its size a power of two (`*size`, its
 * header's code `*code`), `length` bytes of `code` at `at`, the banks from 8000h. */
static uint8_t *new_rom(const FmtSmsRomBanks *banks, const uint8_t *code, size_t length,
                        size_t at, size_t *size, uint8_t *size_code)
{
    unsigned count = banks ? banks->count : 0, i = 0;
    uint8_t *rom;
    *size = FMT_SMS_ROM_SIZE;
    while (*size < FMT_SMS_ROM_SIZE + (size_t)count * FMT_SMS_ROM_BANK) {
        *size *= 2;
        i++;
    }
    *size_code = SIZE_CODES[i];
    rom = (uint8_t *)core_alloc(*size);
    memset(rom, 0xFF, *size);
    memcpy(rom + at, code, length);
    for (i = 0; i < count; i++) {
        if (banks->bank[i]) {
            memcpy(rom + FMT_SMS_ROM_SIZE + (size_t)i * FMT_SMS_ROM_BANK, banks->bank[i],
                   FMT_SMS_ROM_BANK);
        }
    }
    return rom;
}

/* The header at 7FF0h: no product code, version 0, of `region` and `size` (its code). */
static void put_header(uint8_t *rom, size_t size, uint8_t size_code, unsigned region)
{
    uint8_t *h = rom + FMT_SMS_ROM_HEADER;
    memcpy(h, "TMR SEGA", 8);
    h[8] = h[9] = 0xFF;
    memset(h + 12, 0, 3);
    h[15] = (uint8_t)(region | size_code);
    core_put_le16(h + 10, fmt_sms_rom_checksum(rom, size, FMT_SMS_ROM_HEADER));
}

static bool banks_fit(const FmtSmsRomBanks *banks)
{
    return !banks || banks->count <= FMT_SMS_ROM_BANKS;
}

uint8_t *fmt_sms_rom_image(const uint8_t *code, size_t length, unsigned region,
                           const FmtSmsRomBanks *banks, size_t *size)
{
    uint8_t *rom, size_code;
    if (length > FMT_SMS_ROM_HEADER || !banks_fit(banks)) {
        return NULL;
    }
    rom = new_rom(banks, code, length, 0, size, &size_code);
    put_header(rom, *size, size_code, region);
    return rom;
}

uint8_t *fmt_sms_rom_program(uint16_t load, uint16_t entry, uint16_t irq, uint16_t nmi,
                             const uint8_t *code, size_t length, unsigned region, size_t *size)
{
    uint8_t *rom, size_code;
    if (load < RAM_FROM || (size_t)load + length + FMT_SMS_ROM_STACK > RAM_END) {
        return NULL;
    }
    if (FMT_SMS_ROM_CODE + length > FMT_SMS_ROM_HEADER) {
        return NULL;
    }
    rom = new_rom(NULL, code, length, FMT_SMS_ROM_CODE, size, &size_code);
    memcpy(rom, COPIER, sizeof COPIER);
    core_put_le16(rom + AT_CODE, FMT_SMS_ROM_CODE);
    core_put_le16(rom + AT_LOAD, load);
    core_put_le16(rom + AT_LENGTH, (uint16_t)length);
    core_put_le16(rom + AT_ENTRY, entry);
    rom[0x38] = JP;
    core_put_le16(rom + 0x39, irq);
    if (nmi != 0) {
        rom[0x66] = JP;
        core_put_le16(rom + 0x67, nmi);
    }
    put_header(rom, *size, size_code, region);
    return rom;
}
