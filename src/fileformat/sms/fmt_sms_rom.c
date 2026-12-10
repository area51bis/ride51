/*
 * fileformat/sms/fmt_sms_rom.c - Master System cartridges (see fmt_sms_rom.h).
 */
#include "fileformat/sms/fmt_sms_rom.h"

#include "core/alloc.h"
#include "core/bytes.h"

#include <string.h>

#define RAM_FROM   0xC000u
#define RAM_END    0xE000u     /* (above it the RAM again, the mapper's registers at its end) */
#define REGION_SMS 0x40u       /* an export Master System */
#define SIZE_32K   0x0Cu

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

/* A cartridge of `size` bytes (filled with FFh), `length` bytes of `code` at `at`. */
static uint8_t *new_rom(size_t size, const uint8_t *code, size_t length, size_t at)
{
    uint8_t *rom = (uint8_t *)core_alloc(size);
    memset(rom, 0xFF, size);
    memcpy(rom + at, code, length);
    return rom;
}

/* The header at 7FF0h: no product code, version 0, an export SMS of 32 KB (Ch). */
static void put_header(uint8_t *rom)
{
    uint8_t *h = rom + FMT_SMS_ROM_HEADER;
    memcpy(h, "TMR SEGA", 8);
    h[8] = h[9] = 0xFF;
    memset(h + 12, 0, 3);
    h[15] = (uint8_t)(REGION_SMS | SIZE_32K);
    core_put_le16(h + 10, fmt_sms_rom_checksum(rom, FMT_SMS_ROM_SIZE, FMT_SMS_ROM_HEADER));
}

uint8_t *fmt_sms_rom_image(const uint8_t *code, size_t length, size_t *size)
{
    uint8_t *rom;
    if (length > FMT_SMS_ROM_HEADER) {
        return NULL;
    }
    *size = FMT_SMS_ROM_SIZE;
    rom = new_rom(*size, code, length, 0);
    put_header(rom);
    return rom;
}

uint8_t *fmt_sms_rom_program(uint16_t load, uint16_t entry, uint16_t irq, uint16_t nmi,
                             const uint8_t *code, size_t length, size_t *size)
{
    uint8_t *rom;
    if (load < RAM_FROM || (size_t)load + length + FMT_SMS_ROM_STACK > RAM_END) {
        return NULL;
    }
    if (FMT_SMS_ROM_CODE + length > FMT_SMS_ROM_HEADER) {
        return NULL;
    }
    *size = FMT_SMS_ROM_SIZE;
    rom = new_rom(*size, code, length, FMT_SMS_ROM_CODE);
    memcpy(rom, COPIER, sizeof COPIER);
    core_put_le16(rom + AT_CODE, FMT_SMS_ROM_CODE);
    core_put_le16(rom + AT_LOAD, load);
    core_put_le16(rom + AT_LENGTH, (uint16_t)length);
    core_put_le16(rom + AT_ENTRY, entry);
    rom[0x38] = JP;
    core_put_le16(rom + 0x39, irq);
    rom[0x66] = JP;
    core_put_le16(rom + 0x67, nmi);
    put_header(rom);
    return rom;
}
