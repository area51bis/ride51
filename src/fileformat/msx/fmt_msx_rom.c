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

/* The 32 KB one's, at 4010h: di; ld a,1 / ld (7000h),a (a MegaROM's bank 1 in page 2);
 * in a,(A8h) / ld b,a / push bc; page 2 page 1's slot (and
 * 0Ch / rlca / rlca / ld c,a / ld a,b / and CFh / or c / out (A8h),a); ld hl,8000h /
 * ld de,C000h / ld bc,high / ldir; pop bc; page 2 page 3's slot (ld a,b / and C0h / rrca /
 * rrca / ld c,a / ld a,b / and CFh / or c / out (A8h),a); ld hl,code / ld de,load /
 * ld bc,low / ldir; ld hl,C000h+past / ld de,load+low / ld bc,gap / ldir (or two nops: no
 * gap); jp entry */
static const uint8_t COPIER32[] = {
    0xF3, 0x3E, 0x01, 0x32, 0x00, 0x70,
    0xDB, 0xA8, 0x47, 0xC5, 0xE6, 0x0C, 0x07, 0x07, 0x4F, 0x78, 0xE6, 0xCF, 0xB1, 0xD3,
    0xA8, 0x21, 0x00, 0x80, 0x11, 0x00, 0xC0, 0x01, 0x00, 0x00, 0xED, 0xB0, 0xC1,
    0x78, 0xE6, 0xC0, 0x0F, 0x0F, 0x4F, 0x78, 0xE6, 0xCF, 0xB1, 0xD3, 0xA8,
    0x21, 0x00, 0x00, 0x11, 0x00, 0x00, 0x01, 0x00, 0x00, 0xED, 0xB0,
    0x21, 0x00, 0x00, 0x11, 0x00, 0x00, 0x01, 0x00, 0x00, 0xED, 0xB0,
    0xC3, 0x00, 0x00 };
#define AT32_HIGH    (COPIER_AT + 28u)
#define AT32_CODE    (COPIER_AT + 46u)
#define AT32_LOAD    (COPIER_AT + 49u)
#define AT32_LOW     (COPIER_AT + 52u)
#define AT32_PAST    (COPIER_AT + 57u)
#define AT32_AFTER   (COPIER_AT + 60u)
#define AT32_GAP     (COPIER_AT + 63u)
#define AT32_LDIR    (COPIER_AT + 65u)
#define AT32_ENTRY   (COPIER_AT + 68u)
CORE_STATIC_ASSERT(COPIER_AT + sizeof COPIER32 <= FMT_MSX_ROM_CODE32, copier32_fits);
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
                      uint16_t top, size_t room)
{
    size_t page2 = load < PAGE3 ? CORE_MIN(length, PAGE3 - load) : 0;
    size_t low = CORE_MIN(page2, room - FMT_MSX_ROM_CODE32);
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

/* The 16 KB one. */
static uint8_t *rom16(uint16_t load, uint16_t entry, const uint8_t *code, size_t length)
{
    uint8_t *rom = new_rom(FMT_MSX_ROM_SIZE, COPIER, sizeof COPIER);
    put16(rom + AT_CODE, ROM_ORG + FMT_MSX_ROM_CODE);
    put16(rom + AT_LOAD, load);
    put16(rom + AT_LENGTH, (unsigned)length);
    put16(rom + AT_ENTRY, entry);
    memcpy(rom + FMT_MSX_ROM_CODE, code, length);
    return rom;
}

/* With banks of the mapper's RAM, the loader at the end of the ROM's page 1, its INIT first: di;
 * in a,(A8h) / push af; page 2 page 3's slot (and C0h / rrca / rrca / ld c,a / pop af / push
 * af / and CFh / or c / out (A8h),a); LOAD copied to C000h (ld hl,LOAD / ld de,C000h /
 * ld bc,size / ldir); for each pair of the table (ROM bank, segment; 0 its end): ld hl,table;
 * L: ld a,(hl) / or a / jr z,E / ld b,a / inc hl / ld c,(hl) / inc hl / push hl / call C000h /
 * pop hl / jr L; E: pop af / out (A8h),a (the slots back); jp the copier. */
static const uint8_t LOADER[] = {
    0xF3, 0xDB, 0xA8, 0xF5, 0xE6, 0xC0, 0x0F, 0x0F, 0x4F, 0xF1, 0xF5, 0xE6, 0xCF, 0xB1, 0xD3,
    0xA8, 0x21, 0x00, 0x00, 0x11, 0x00, 0xC0, 0x01, 0x00, 0x00, 0xED, 0xB0,
    0x21, 0x00, 0x00, 0x7E, 0xB7, 0x28, 0x0B, 0x47, 0x23, 0x4E, 0x23, 0xE5, 0xCD, 0x00, 0xC0,
    0xE1, 0x18, 0xF1,
    0xF1, 0xD3, 0xA8, 0xC3, 0x00, 0x00 };
#define AT_LOADER_LOAD  17u
#define AT_LOADER_SIZE  23u
#define AT_LOADER_TABLE 28u
#define AT_LOADER_JP    49u
CORE_STATIC_ASSERT(sizeof LOADER == AT_LOADER_JP + 2u, loader_ends_with_its_jump);

/* At C000h, B the ROM bank, C the segment: the segment in page 2 (ld a,c / out (FEh),a), the
 * bank at 4000h (ld a,b / ld (6000h),a), ld hl,4000h / ld de,8000h / ld bc,4000h / ldir; page 2
 * segment 1 again and the ROM's bank 0 (ld a,1 / out (FEh),a / xor a / ld (6000h),a); ret. */
static const uint8_t LOAD[] = {
    0x79, 0xD3, 0xFE, 0x78, 0x32, 0x00, 0x60, 0x21, 0x00, 0x40, 0x11, 0x00, 0x80,
    0x01, 0x00, 0x40, 0xED, 0xB0, 0x3E, 0x01, 0xD3, 0xFE, 0xAF, 0x32, 0x00, 0x60, 0xC9 };

/* The loader's room at the end of the ROM's page 1: it, LOAD and the table. */
static size_t loader_room(const FmtMsxRomBanks *banks)
{
    return sizeof LOADER + sizeof LOAD + 2u * banks->count + 1u;
}

/* The loader in `rom`'s page 1 (its INIT now), each bank of `banks` in ROM bank 2 + i loaded
 * into segment banks->ram_first + i. */
static void put_loader(uint8_t *rom, const FmtMsxRomBanks *banks)
{
    size_t at = FMT_MSX_ROM_SIZE - loader_room(banks), load = at + sizeof LOADER;
    size_t table = load + sizeof LOAD;
    unsigned i;
    memcpy(rom + at, LOADER, sizeof LOADER);
    memcpy(rom + load, LOAD, sizeof LOAD);
    put16(rom + at + AT_LOADER_LOAD, (unsigned)(ROM_ORG + load));
    put16(rom + at + AT_LOADER_SIZE, (unsigned)sizeof LOAD);
    put16(rom + at + AT_LOADER_TABLE, (unsigned)(ROM_ORG + table));
    put16(rom + at + AT_LOADER_JP, ROM_ORG + COPIER_AT);
    for (i = 0; i < banks->count; i++) {
        if (banks->bank[i]) {
            rom[table++] = (uint8_t)(2u + i);
            rom[table++] = (uint8_t)(banks->ram_first + i);
        }
    }
    rom[table] = 0;
    put16(rom + 2, (unsigned)(ROM_ORG + at));
}

/* `rom` (`*size` bytes: banks 0 and 1) grown into a MegaROM with `banks` from bank 2, its size
 * a power of two, FMT_MSX_ROM_MEGA at least. */
static uint8_t *with_banks(uint8_t *rom, const FmtMsxRomBanks *banks, size_t *size)
{
    size_t total = FMT_MSX_ROM_MEGA;
    uint8_t *mega;
    unsigned i;
    while (total < FMT_MSX_ROM_SIZE32 + (size_t)banks->count * FMT_MSX_ROM_SIZE) {
        total *= 2u;
    }
    mega = (uint8_t *)core_alloc(total);
    memset(mega, 0xFF, total);
    memcpy(mega, rom, *size);
    core_free(rom);
    for (i = 0; i < banks->count; i++) {
        if (banks->bank[i]) {
            memcpy(mega + FMT_MSX_ROM_SIZE32 + (size_t)i * FMT_MSX_ROM_SIZE, banks->bank[i],
                   FMT_MSX_ROM_SIZE);
        }
    }
    *size = total;
    return mega;
}

uint8_t *fmt_msx_rom_program(uint16_t load, uint16_t entry, const uint8_t *code, size_t length,
                             uint16_t top, const FmtMsxRomBanks *banks, size_t *size)
{
    bool banked = banks && banks->count > 0, loads = banked && banks->ram_first != 0;
    size_t room = FMT_MSX_ROM_SIZE - (loads ? loader_room(banks) : 0u);
    uint8_t *rom;
    if (length == 0 || load < RAM_FROM || (size_t)load + length > top ||
        (banks && banks->count > FMT_MSX_ROM_BANKS)) {
        return NULL;
    }
    if (length > room - FMT_MSX_ROM_CODE) {
        *size = FMT_MSX_ROM_SIZE32;
        rom = rom32(load, entry, code, length, top, room);
    } else {
        *size = FMT_MSX_ROM_SIZE;
        rom = rom16(load, entry, code, length);
    }
    if (rom && loads) {
        put_loader(rom, banks);
    }
    return rom && banked ? with_banks(rom, banks, size) : rom;
}
