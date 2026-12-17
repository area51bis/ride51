/*
 * emu/c64/c64_cart_types.c - The cartridges' kinds, a row each (see c64_cart.h).
 *
 * The CRT's hardware types: what each does at /RESET, with I/O 1 (DE00h)
 * and I/O 2 (DF00h), with the reads and writes it asks for, and its freeze
 * button. Here the games' and banked ones; the freezers and utilities in
 * c64_cart_freezers.c.
 */
#include "emu/c64/c64_cart_internal.h"

#define EPYX_CHARGE 512u         /* Epyx FastLoad's capacitor: cycles from an access */

static void reset_8k(C64Cart *c, EmuTime now)
{
    CORE_UNUSED(now);
    c64_cart_bank16(c, M_8K, 0);
}

void c64_cart_reset_16k(C64Cart *c, EmuTime now)
{
    CORE_UNUSED(now);
    c64_cart_bank16(c, M_16K, 0);
}

/* ---- Normal: 8 KB, 16 KB or Ultimax, as the CRT's lines say ---- */

static void normal_reset(C64Cart *c, EmuTime now)
{
    CORE_UNUSED(now);
    c64_cart_set(c, c->crt_exrom == 0, c->crt_game == 0, c64_cart_roml(c, 0),
                 c64_cart_romh(c, 0));
}

/* ---- Simons' BASIC: 16 KB; reading DE00h makes it 8 KB, writing 16 KB again ---- */

static bool simons_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek,
                           uint8_t *value)
{
    CORE_UNUSED(now);
    CORE_UNUSED(value);
    if (!peek && !c64_cart_io2(address)) {
        c64_cart_bank16(c, M_8K, 0);
    }
    return false;
}

static void simons_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(value);
    CORE_UNUSED(now);
    if (!c64_cart_io2(address)) {
        c64_cart_bank16(c, M_16K, 0);
    }
}

/* ---- Ocean: 8 KB banks by DE00h's bits 0-5, ROMH the same bank (16 KB ones) ---- */

static void ocean_bank(C64Cart *c, unsigned bank)
{
    const uint8_t *rom = (c->present[bank % c->banks] & 1u) != 0 ? c64_cart_roml(c, bank)
                                                                  : c64_cart_romh(c, bank);
    c->bank = bank;
    c64_cart_set(c, c->crt_exrom == 0, c->crt_game == 0, rom, rom);
}

static void ocean_reset(C64Cart *c, EmuTime now)
{
    CORE_UNUSED(now);
    ocean_bank(c, 0);
}

static void ocean_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    if (!c64_cart_io2(address)) {
        ocean_bank(c, value & 0x3Fu);
    }
}

/* ---- Fun Play, Power Play: 8 KB banks by DE00h (bits 3-5 and 0), 86h switching it off ---- */

static void funplay_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    if (!c64_cart_io2(address)) {
        c64_cart_bank16(c, value == 0x86u ? M_OFF : M_8K,
                        ((value >> 3) & 7u) | ((value & 1u) << 3));
    }
}

/* ---- Super Games: 16 KB banks by DF00h's bits 0-1, bit 2 off, bit 3 no more writes ---- */

static void supergames_reset(C64Cart *c, EmuTime now)
{
    CORE_UNUSED(now);
    c64_cart_bank16(c, M_16K, 0);
}

static void supergames_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    if (c64_cart_io2(address) && (c->control & 0x08u) == 0) {
        c->control = value;
        c64_cart_bank16(c, (value & 0x04u) ? M_OFF : M_16K, value & 3u);
    }
}

/* ---- Epyx FastLoad: 8 KB while a capacitor is charged (an access to ROML or DE00h charges
 * it; empty 512 cycles later); DF00h its ROM's last page always ---- */

static void epyx_charge(C64Cart *c, EmuTime now)
{
    c->off_at = now + EPYX_CHARGE;
    if (!c->exrom) {
        c64_cart_set(c, true, false, NULL, NULL);
    }
}

static void epyx_reset(C64Cart *c, EmuTime now)
{
    c->exrom = false;
    epyx_charge(c, now);
}

static bool epyx_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    if (c64_cart_io2(address)) {
        *value = c64_cart_roml(c, 0)[0x1F00u | (address & PAGE)];
        return true;
    }
    if (!peek) {
        epyx_charge(c, now);
    }
    return false;
}

static bool epyx_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    if (now >= c->off_at) {                       /* empty: the RAM below from then on */
        if (!peek) {
            c64_cart_set(c, false, false, NULL, NULL);
        }
        return false;
    }
    if (!peek) {
        c->off_at = now + EPYX_CHARGE;
    }
    *value = c64_cart_roml(c, 0)[address & (C64_CART_BANK - 1u)];
    return true;
}

/* ---- Westermann Learning: 16 KB; reading I/O 2 makes it 8 KB ---- */

static bool westermann_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek,
                               uint8_t *value)
{
    CORE_UNUSED(now);
    CORE_UNUSED(value);
    if (!peek && c64_cart_io2(address)) {
        c64_cart_bank16(c, M_8K, 0);
    }
    return false;
}

/* ---- Rex Utility: 8 KB; reading DF00h-DFBFh switches it off, DFC0h-DFFFh on ---- */

static bool rex_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    CORE_UNUSED(now);
    CORE_UNUSED(value);
    if (!peek && c64_cart_io2(address)) {
        c64_cart_bank16(c, (address & PAGE) < 0xC0u ? M_OFF : M_8K, 0);
    }
    return false;
}

/* ---- C64 Game System, System 3: 8 KB banks by the address written in DE00h-DEFFh ---- */

static void gs_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(value);
    CORE_UNUSED(now);
    if (!c64_cart_io2(address)) {
        c64_cart_bank16(c, M_8K, address & 0x3Fu);
    }
}

/* ---- Warp Speed: 16 KB; writing I/O 2 switches it off, I/O 1 on; DE00h-DFFFh ROML's last
 * pages always ---- */

static void warpspeed_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(value);
    CORE_UNUSED(now);
    c64_cart_bank16(c, c64_cart_io2(address) ? M_OFF : M_16K, 0);
}

/* ---- Comal-80: 16 KB banks by DE00h; Commodore's board: bit 6 off, bits 0-2 the bank; the
 * users group's (grey, subtype 1): bits 5-6 the mode, bits 0-1 the bank ---- */

static void comal_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    static const uint8_t GREY[4] = { M_16K, M_ULTIMAX, M_8K, M_OFF };
    CORE_UNUSED(now);
    if (c64_cart_io2(address)) {
        return;
    }
    if (c->crt_subtype == 1u) {
        c64_cart_bank16(c, GREY[(value >> 5) & 3u], value & 3u);
    } else {
        c64_cart_bank16(c, (value & 0x40u) ? M_OFF : M_16K, value & 7u);
    }
}

/* ---- Structured BASIC: 8 KB banks; DE00h-DE03h (any access): 0-1 bank 0, 2 bank 1, 3 off ---- */

static void stb_access(C64Cart *c, uint16_t address)
{
    static const uint8_t MODE[4] = { M_8K, M_8K, M_8K, M_OFF };
    if (!c64_cart_io2(address)) {
        c64_cart_bank16(c, MODE[address & 3u], (address & 3u) == 2u ? 1u : 0u);
    }
}

static bool stb_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    CORE_UNUSED(now);
    CORE_UNUSED(value);
    if (!peek) {
        stb_access(c, address);
    }
    return false;
}

static void stb_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(value);
    CORE_UNUSED(now);
    stb_access(c, address);
}

/* ---- Ross: 16 KB banks; reading DE00h picks bank 1 (32 KB ones), reading DF00h switches it
 * off ---- */

static bool ross_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    CORE_UNUSED(now);
    CORE_UNUSED(value);
    if (!peek) {
        bool off = c64_cart_io2(address);
        c64_cart_bank16(c, off ? M_OFF : M_16K, off ? c->bank : 1u);
    }
    return false;
}

/* ---- MACH 5: 8 KB (or 4 KB twice); DE00h-DFFFh ROML's last pages ---- */

static bool mach5_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek,
                          uint8_t *value)
{
    CORE_UNUSED(now);
    CORE_UNUSED(peek);
    return c64_cart_last_pages(c, address, value);
}

/* ---- Dinamic: 8 KB banks, reading DE00h-DE0Fh choosing them ---- */

static bool dinamic_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek,
                            uint8_t *value)
{
    CORE_UNUSED(now);
    CORE_UNUSED(value);
    if (!peek && !c64_cart_io2(address)) {
        c64_cart_bank16(c, M_8K, address & 0x0Fu);
    }
    return false;
}

/* ---- Zaxxon: 4 KB ROML twice; reading 8000h-8FFFh shows ROMH bank 0, 9000h-9FFFh bank 1 ---- */

static void zaxxon_reset(C64Cart *c, EmuTime now)
{
    CORE_UNUSED(now);
    c64_cart_set(c, true, true, NULL, c64_cart_romh(c, 0));
}

static bool zaxxon_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    CORE_UNUSED(now);
    if (address >= 0xA000u) {
        return false;
    }
    if (!peek && c->romh != c64_cart_romh(c, (address >> 12) & 1u)) {
        c64_cart_set(c, true, true, NULL, c64_cart_romh(c, (address >> 12) & 1u));
    }
    *value = c64_cart_roml(c, 0)[address & 0x0FFFu];
    return true;
}

/* ---- Magic Desk: 8 KB banks by DE00h's bits 0-6, bit 7 switching it off ---- */

static void magicdesk_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    if (!c64_cart_io2(address)) {
        c64_cart_bank16(c, (value & 0x80u) ? M_OFF : M_8K, value & 0x7Fu);
    }
}

/* ---- EasyFlash: 64 banks of flash (ROML's chip, ROMH's), DE00h the bank, DE02h the lines
 * (bit 0 /GAME, 1 /EXROM, 2 /GAME by bit 0 or by the boot jumper: low), 256 bytes of RAM at
 * DF00h ---- */

enum { EF_GAME = 0x01, EF_EXROM = 0x02, EF_MODE = 0x04, EF_LED = 0x80 };

static void easyflash_apply(C64Cart *c)
{
    bool game = (c->control & EF_MODE) != 0 ? (c->control & EF_GAME) != 0 : true;
    c->roml_writes = true;
    c->romh_writes = true;
    c64_cart_set(c, (c->control & EF_EXROM) != 0, game,
                 c64_flash_reading(&c->flash[0]) ? c64_cart_roml(c, c->bank) : NULL,
                 c64_flash_reading(&c->flash[1]) ? c64_cart_romh(c, c->bank) : NULL);
}

static void easyflash_reset(C64Cart *c, EmuTime now)
{
    CORE_UNUSED(now);
    c64_flash_init(&c->flash[0], c->flash[0].data, c->flash[0].size, c->flash[0].stride);
    c64_flash_init(&c->flash[1], c->flash[1].data, c->flash[1].size, c->flash[1].stride);
    easyflash_apply(c);                           /* Ultimax: it boots */
}

static void easyflash_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    if (c64_cart_io2(address)) {
        c->ram[address & PAGE] = value;
        return;
    }
    if ((address & 2u) == 0) {
        c->bank = value & 0x3Fu;
    } else {
        c->control = (uint8_t)(value & (EF_LED | EF_MODE | EF_EXROM | EF_GAME));
    }
    easyflash_apply(c);
}

static bool easyflash_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek,
                              uint8_t *value)
{
    CORE_UNUSED(now);
    CORE_UNUSED(peek);
    if (!c64_cart_io2(address)) {
        return false;
    }
    *value = c->ram[address & PAGE];
    return true;
}

/* The chip a ROML or ROMH address is in, and the offset there. */
static C64Flash *easyflash_chip(C64Cart *c, uint16_t address, uint32_t *offset)
{
    *offset = c->bank * C64_CART_BANK + (address & (C64_CART_BANK - 1u));
    return &c->flash[address >= 0xA000u ? 1 : 0];
}

static bool easyflash_read(C64Cart *c, uint16_t address, EmuTime now, bool peek,
                           uint8_t *value)
{
    uint32_t offset;
    C64Flash *chip = easyflash_chip(c, address, &offset);
    CORE_UNUSED(now);
    CORE_UNUSED(peek);
    *value = c64_flash_read(chip, offset);
    return true;
}

static void easyflash_write(C64Cart *c, uint16_t address, uint8_t value)
{
    uint32_t offset;
    C64Flash *chip = easyflash_chip(c, address, &offset);
    bool reading = c64_flash_reading(chip);
    if (c64_flash_write(chip, offset, value)) {
        c->modified = true;
    }
    if (reading != c64_flash_reading(chip)) {
        easyflash_apply(c);
    }
}

/* ---- The table ---- */

static const C64CartType TYPES[] = {
    { 0, "Normal", 0, false, normal_reset, NULL, NULL, NULL, NULL, NULL },
    { 4, "Simons' BASIC", 0, false, c64_cart_reset_16k, simons_io_read, simons_io_write, NULL, NULL,
      NULL },
    { 5, "Ocean", 0, false, ocean_reset, NULL, ocean_io_write, NULL, NULL, NULL },
    { 7, "Fun Play", 0, false, reset_8k, NULL, funplay_io_write, NULL, NULL, NULL },
    { 8, "Super Games", 0, false, supergames_reset, NULL, supergames_io_write, NULL, NULL,
      NULL },
    { 10, "Epyx FastLoad", 0, false, epyx_reset, epyx_io_read, NULL, epyx_read, NULL, NULL },
    { 11, "Westermann Learning", 0, false, c64_cart_reset_16k, westermann_io_read, NULL, NULL, NULL,
      NULL },
    { 12, "Rex Utility", 0, false, reset_8k, rex_io_read, NULL, NULL, NULL, NULL },
    { 15, "C64 Game System", 0, false, reset_8k, NULL, gs_io_write, NULL, NULL, NULL },
    { 16, "Warp Speed", 0, false, c64_cart_reset_16k, mach5_io_read, warpspeed_io_write, NULL, NULL,
      NULL },
    { 17, "Dinamic", 0, false, reset_8k, dinamic_io_read, NULL, NULL, NULL, NULL },
    { 18, "Zaxxon", 0, false, zaxxon_reset, NULL, NULL, zaxxon_read, NULL, NULL },
    { 19, "Magic Desk", 0, false, reset_8k, NULL, magicdesk_io_write, NULL, NULL, NULL },
    { 21, "Comal-80", 0, false, c64_cart_reset_16k, NULL, comal_io_write, NULL, NULL, NULL },
    { 22, "Structured BASIC", 0, false, reset_8k, stb_io_read, stb_io_write, NULL, NULL,
      NULL },
    { 23, "Ross", 0, false, c64_cart_reset_16k, ross_io_read, NULL, NULL, NULL, NULL },
    { 32, "EasyFlash", 64, true, easyflash_reset, easyflash_io_read, easyflash_io_write,
      easyflash_read, easyflash_write, NULL },
    { 51, "MACH 5", 0, false, reset_8k, mach5_io_read, NULL, NULL, NULL, NULL },
};

const C64CartType *c64_cart_type_find(uint16_t id)
{
    unsigned i;
    for (i = 0; i < CORE_ARRAY_COUNT(TYPES); i++) {
        if (TYPES[i].id == id) {
            return &TYPES[i];
        }
    }
    for (i = 0; i < C64_CART_FREEZER_COUNT; i++) {
        if (C64_CART_FREEZERS[i].id == id) {
            return &C64_CART_FREEZERS[i];
        }
    }
    return NULL;
}

const C64CartType *c64_cart_type_at(unsigned index)
{
    return index < CORE_ARRAY_COUNT(TYPES) ? &TYPES[index]
           : index - CORE_ARRAY_COUNT(TYPES) < C64_CART_FREEZER_COUNT
               ? &C64_CART_FREEZERS[index - CORE_ARRAY_COUNT(TYPES)] : NULL;
}
