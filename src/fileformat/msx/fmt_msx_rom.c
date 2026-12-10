/*
 * fileformat/msx/fmt_msx_rom.c - A RAM program as an MSX cartridge (see
 * fmt_msx_rom.h).
 */
#include "fileformat/msx/fmt_msx_rom.h"

#include "core/alloc.h"

#include <string.h>

#define ROM_ORG  0x4000u
#define RAM_FROM 0x8000u

/* 4000h "AB", INIT 4010h; 4010h: di; page 2 the RAM's slot, page 3's (in a,(A8h) / ld b,a /
 * and C0h / rrca / rrca / ld c,a / ld a,b / and CFh / or c / out (A8h),a); ld hl,code /
 * ld de,load / ld bc,length / ldir / jp entry */
static const uint8_t COPIER[] = { 0xF3, 0xDB, 0xA8, 0x47, 0xE6, 0xC0, 0x0F, 0x0F, 0x4F, 0x78,
                                  0xE6, 0xCF, 0xB1, 0xD3, 0xA8, 0x21, 0x00, 0x00, 0x11, 0x00,
                                  0x00, 0x01, 0x00, 0x00, 0xED, 0xB0, 0xC3, 0x00, 0x00 };
#define COPIER_AT 0x10u
#define AT_CODE   (COPIER_AT + 16u)
#define AT_LOAD   (COPIER_AT + 19u)
#define AT_LENGTH (COPIER_AT + 22u)
#define AT_ENTRY  (COPIER_AT + 27u)

static void put16(uint8_t *at, unsigned value)
{
    at[0] = (uint8_t)value;
    at[1] = (uint8_t)(value >> 8);
}

/* The 32 KB one's, at 4010h: di; in a,(A8h) / ld b,a / push bc; page 2 page 1's slot (and
 * 0Ch / rlca / rlca / ld c,a / ld a,b / and CFh / or c / out (A8h),a); ld hl,8000h /
 * ld de,C000h / ld bc,high / ldir; pop bc; page 2 page 3's slot (ld a,b / and C0h / rrca /
 * rrca / ld c,a / ld a,b / and CFh / or c / out (A8h),a); ld hl,code / ld de,load /
 * ld bc,low / ldir; ld hl,C000h+past / ld de,load+low / ld bc,gap / ldir (or two nops: no
 * gap); jp entry */
static const uint8_t COPIER32[] = {
    0xF3, 0xDB, 0xA8, 0x47, 0xC5, 0xE6, 0x0C, 0x07, 0x07, 0x4F, 0x78, 0xE6, 0xCF, 0xB1, 0xD3,
    0xA8, 0x21, 0x00, 0x80, 0x11, 0x00, 0xC0, 0x01, 0x00, 0x00, 0xED, 0xB0, 0xC1,
    0x78, 0xE6, 0xC0, 0x0F, 0x0F, 0x4F, 0x78, 0xE6, 0xCF, 0xB1, 0xD3, 0xA8,
    0x21, 0x00, 0x00, 0x11, 0x00, 0x00, 0x01, 0x00, 0x00, 0xED, 0xB0,
    0x21, 0x00, 0x00, 0x11, 0x00, 0x00, 0x01, 0x00, 0x00, 0xED, 0xB0,
    0xC3, 0x00, 0x00 };
#define AT32_HIGH    (COPIER_AT + 23u)
#define AT32_CODE    (COPIER_AT + 41u)
#define AT32_LOAD    (COPIER_AT + 44u)
#define AT32_LOW     (COPIER_AT + 47u)
#define AT32_PAST    (COPIER_AT + 52u)
#define AT32_AFTER   (COPIER_AT + 55u)
#define AT32_GAP     (COPIER_AT + 58u)
#define AT32_LDIR    (COPIER_AT + 60u)
#define AT32_ENTRY   (COPIER_AT + 63u)
#define PAGE3       0xC000u

/* The ROM's header and its copier. */
static uint8_t *new_rom(size_t size, const uint8_t *copier, size_t copier_size)
{
    uint8_t *rom = (uint8_t *)core_alloc(size);
    memset(rom, 0xFF, size);
    memset(rom, 0, COPIER_AT);
    rom[0] = 'A';
    rom[1] = 'B';
    put16(rom + 2, ROM_ORG + COPIER_AT);
    memcpy(rom + COPIER_AT, copier, copier_size);
    return rom;
}

/* 32 KB: the program's bytes for page 2's RAM in the ROM's page 1 as far as they fit (`low`),
 * the rest of them (`gap`) after those for page 3 (`past`) in the ROM's page 2. */
static uint8_t *rom32(uint16_t load, uint16_t entry, const uint8_t *code, size_t length,
                      uint16_t top)
{
    size_t page2 = load < PAGE3 ? CORE_MIN(length, PAGE3 - load) : 0;
    size_t low = CORE_MIN(page2, FMT_MSX_ROM_SIZE - FMT_MSX_ROM_CODE32);
    size_t gap = page2 - low, past = length - page2;
    uint8_t *rom;
    if (page2 == 0 || PAGE3 + past + gap > top) {
        return NULL;
    }
    rom = new_rom(FMT_MSX_ROM_SIZE32, COPIER32, sizeof COPIER32);
    put16(rom + AT32_HIGH, (unsigned)(past + gap));
    put16(rom + AT32_CODE, ROM_ORG + FMT_MSX_ROM_CODE32);
    put16(rom + AT32_LOAD, load);
    put16(rom + AT32_LOW, (unsigned)low);
    put16(rom + AT32_PAST, (unsigned)(PAGE3 + past));
    put16(rom + AT32_AFTER, (unsigned)(load + low));
    put16(rom + AT32_GAP, (unsigned)gap);
    if (gap == 0) {
        rom[AT32_LDIR] = 0x00;
        rom[AT32_LDIR + 1] = 0x00;
    }
    put16(rom + AT32_ENTRY, entry);
    memcpy(rom + FMT_MSX_ROM_CODE32, code, low);
    memcpy(rom + FMT_MSX_ROM_SIZE, code + page2, past);
    memcpy(rom + FMT_MSX_ROM_SIZE + past, code + low, gap);
    return rom;
}

uint8_t *fmt_msx_rom_program(uint16_t load, uint16_t entry, const uint8_t *code, size_t length,
                             uint16_t top, size_t *size)
{
    uint8_t *rom;
    if (length == 0 || load < RAM_FROM || (size_t)load + length > top) {
        return NULL;
    }
    if (length > FMT_MSX_ROM_MAX) {
        *size = FMT_MSX_ROM_SIZE32;
        return rom32(load, entry, code, length, top);
    }
    rom = new_rom(FMT_MSX_ROM_SIZE, COPIER, sizeof COPIER);
    put16(rom + AT_CODE, ROM_ORG + FMT_MSX_ROM_CODE);
    put16(rom + AT_LOAD, load);
    put16(rom + AT_LENGTH, (unsigned)length);
    put16(rom + AT_ENTRY, entry);
    memcpy(rom + FMT_MSX_ROM_CODE, code, length);
    *size = FMT_MSX_ROM_SIZE;
    return rom;
}
