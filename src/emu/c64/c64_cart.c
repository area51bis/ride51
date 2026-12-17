/*
 * emu/c64/c64_cart.c - Cartridges: CRT files, the banks, flash (see c64_cart.h).
 */
#include "emu/c64/c64_cart.h"

#include "core/alloc.h"

#include <stdio.h>
#include <string.h>

#define CRT_SIGNATURE "C64 CARTRIDGE   "
#define CRT_HEADER    0x40u
#define CHIP_HEADER   0x10u
#define BANK_PAIR     (2u * C64_CART_BANK)   /* a bank's ROML and ROMH */

enum { CHIP_ROM = 0, CHIP_RAM = 1, CHIP_FLASH = 2 };
enum { HAS_ROML = 1, HAS_ROMH = 2 };

static uint32_t be16(const uint8_t *p)
{
    return (uint32_t)p[0] << 8 | p[1];
}

static uint32_t be32(const uint8_t *p)
{
    return be16(p) << 16 | be16(p + 2);
}

static void put16(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void put32(uint8_t *p, uint32_t v)
{
    put16(p, v >> 16);
    put16(p + 2, v);
}

/* ---- Flash (AM29F040) ------------------------------------------------------------ */

enum { FLASH_READ, FLASH_AUTOSELECT, FLASH_PROGRAM, FLASH_ERASE };
#define FLASH_SECTOR 0x10000u
#define FLASH_MAKER  0x01u      /* AMD */
#define FLASH_DEVICE 0xA4u      /* AM29F040 */

void c64_flash_init(C64Flash *f, uint8_t *data, uint32_t size, uint32_t stride)
{
    f->data = data;
    f->size = size;
    f->stride = stride;
    f->step = 0;
    f->mode = FLASH_READ;
}

/* The byte at a chip's `offset`. */
static uint8_t *flash_at(const C64Flash *f, uint32_t offset)
{
    offset %= f->size;
    return f->data + (offset / C64_CART_BANK) * f->stride + offset % C64_CART_BANK;
}

/* `size` bytes from `offset` (a whole number of banks) erased. */
static void flash_erase(C64Flash *f, uint32_t offset, uint32_t size)
{
    uint32_t at;
    for (at = offset; at < offset + size; at += C64_CART_BANK) {
        memset(flash_at(f, at), 0xFF, C64_CART_BANK);
    }
}

uint8_t c64_flash_read(const C64Flash *f, uint32_t offset)
{
    static const uint8_t CODES[4] = { FLASH_MAKER, FLASH_DEVICE, 0x00, 0x00 };
    if (f->mode == FLASH_AUTOSELECT) {
        return CODES[offset & 3u];
    }
    return *flash_at(f, offset);
}

bool c64_flash_reading(const C64Flash *f)
{
    return f->mode != FLASH_AUTOSELECT;
}

/* Programs and erases end at once (their status reads are the data's). */
bool c64_flash_write(C64Flash *f, uint32_t offset, uint8_t value)
{
    uint32_t unlock = offset & 0x7FFu;
    offset %= f->size;
    if (f->mode == FLASH_PROGRAM) {
        uint8_t *at = flash_at(f, offset), was = *at;
        *at &= value;                           /* bits only cleared */
        f->mode = FLASH_READ;
        return *at != was;
    }
    if (value == 0xF0u) {
        f->mode = FLASH_READ;
        f->step = 0;
        return false;
    }
    switch (f->step) {
    case 0:
        f->step = unlock == 0x555u && value == 0xAAu ? 1u : 0u;
        return false;
    case 1:
        f->step = unlock == 0x2AAu && value == 0x55u ? 2u : 0u;
        return false;
    default:
        f->step = 0;
        break;
    }
    if (f->mode == FLASH_ERASE) {
        f->mode = FLASH_READ;
        if (value == 0x30u) {
            flash_erase(f, offset & ~(FLASH_SECTOR - 1u), FLASH_SECTOR);
            return true;
        }
        if (value == 0x10u && unlock == 0x555u) {
            flash_erase(f, 0, f->size);
            return true;
        }
        return false;
    }
    if (unlock == 0x555u) {
        f->mode = value == 0xA0u ? FLASH_PROGRAM : value == 0x90u ? FLASH_AUTOSELECT
                  : value == 0x80u ? FLASH_ERASE : f->mode;
    }
    return false;
}

/* ---- Banks ----------------------------------------------------------------------- */

uint8_t *c64_cart_roml(const C64Cart *c, unsigned bank)
{
    return c->rom + (size_t)(bank % c->banks) * BANK_PAIR;
}

uint8_t *c64_cart_romh(const C64Cart *c, unsigned bank)
{
    return c64_cart_roml(c, bank) + C64_CART_BANK;
}

void c64_cart_set(C64Cart *c, bool exrom, bool game, const uint8_t *roml, const uint8_t *romh)
{
    c->exrom = exrom;
    c->game = game;
    c->roml = roml;
    c->romh = romh;
    c->changed = true;
}

/* ---- CRT files ------------------------------------------------------------------- */

/* A CHIP packet's bytes into the banks: 4 KB (twice), 8 KB or 16 KB (ROML and ROMH). */
static bool put_chip(C64Cart *c, unsigned bank, uint32_t load, const uint8_t *bytes,
                     uint32_t size, CoreError *err)
{
    uint8_t *pair = c->rom + (size_t)bank * BANK_PAIR;
    bool high = load >= 0xA000u;
    uint8_t *at = high ? pair + C64_CART_BANK : pair;
    if (size == 0x4000u && load == 0x8000u) {
        memcpy(pair, bytes, size);
        c->present[bank] |= HAS_ROML | HAS_ROMH;
    } else if (size == C64_CART_BANK || size == 0x1000u) {
        memcpy(at, bytes, size);
        if (size == 0x1000u) {
            memcpy(at + 0x1000u, bytes, size);
        }
        c->present[bank] |= high ? HAS_ROMH : HAS_ROML;
    } else {
        core_error_set(err, CORE_STATUS_UNSUPPORTED,
                       "a chip of %u bytes at %04Xh (4, 8 or 16 KB)", (unsigned)size,
                       (unsigned)load);
        return false;
    }
    return true;
}

/* The packets' banks counted, then put in place. */
static bool read_chips(C64Cart *c, const uint8_t *data, size_t size, size_t first,
                       CoreError *err)
{
    size_t at;
    unsigned pass;
    for (pass = 0; pass < 2u; pass++) {
        for (at = first; at + CHIP_HEADER <= size;) {
            const uint8_t *p = data + at;
            uint32_t length = be32(p + 4), bank = be16(p + 10), bytes = be16(p + 14);
            if (memcmp(p, "CHIP", 4) != 0 || length < CHIP_HEADER + bytes
                || length > size - at) {
                core_error_set(err, CORE_STATUS_PARSE_ERROR, "a broken CHIP packet at %zu",
                               at);
                return false;
            }
            if (bank >= C64_CART_MAX_BANK) {
                core_error_set(err, CORE_STATUS_UNSUPPORTED, "bank %u (at most %u)",
                               (unsigned)bank, C64_CART_MAX_BANK - 1u);
                return false;
            }
            if (pass == 0) {
                c->banks = bank + 1u > c->banks ? bank + 1u : c->banks;
            } else if (be16(p + 8) != CHIP_RAM
                       && !put_chip(c, bank, be16(p + 12), p + CHIP_HEADER, bytes, err)) {
                return false;
            }
            at += length;
        }
        if (pass == 0) {
            if (c->banks == 0) {
                core_error_set(err, CORE_STATUS_PARSE_ERROR, "no CHIP packet");
                return false;
            }
            if (c->type->banks > c->banks) {
                c->banks = c->type->banks;
            }
            c->rom = (uint8_t *)core_alloc((size_t)c->banks * BANK_PAIR);
            memset(c->rom, 0xFF, (size_t)c->banks * BANK_PAIR);
        }
    }
    return true;
}

bool c64_cart_open(C64Cart *c, const uint8_t *data, size_t size, CoreError *err)
{
    uint32_t header;
    memset(c, 0, sizeof *c);
    if (size < CRT_HEADER || memcmp(data, CRT_SIGNATURE, 16) != 0) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "not a CRT file (no \"%s\")",
                       CRT_SIGNATURE);
        return false;
    }
    header = be32(data + 0x10);
    c->type = c64_cart_type_find((uint16_t)be16(data + 0x16));
    if (c->type == NULL) {
        core_error_set(err, CORE_STATUS_UNSUPPORTED, "a cartridge of type %u, not known yet",
                       (unsigned)be16(data + 0x16));
        return false;
    }
    if (header < CRT_HEADER - 0x20u || header > size) {
        header = CRT_HEADER;                      /* some tools wrote it wrong */
    }
    c->version = (uint16_t)be16(data + 0x14);
    c->crt_exrom = data[0x18];
    c->crt_game = data[0x19];
    c->crt_subtype = data[0x1A];
    memcpy(c->name, data + 0x20, 32);
    if (!read_chips(c, data, size, header, err)) {
        c64_cart_close(c);
        return false;
    }
    if (c->type->flash) {
        c64_flash_init(&c->flash[0], c->rom, c->banks * C64_CART_BANK, BANK_PAIR);
        c64_flash_init(&c->flash[1], c->rom + C64_CART_BANK, c->banks * C64_CART_BANK,
                       BANK_PAIR);
    }
    c64_cart_reset(c, 0);
    return true;
}

void c64_cart_close(C64Cart *c)
{
    core_free(c->rom);
    memset(c, 0, sizeof *c);
}

/* Whether 8 KB of flash are erased. */
static bool blank(const uint8_t *half)
{
    size_t i;
    for (i = 0; i < C64_CART_BANK && half[i] == 0xFFu; i++) {
    }
    return i == C64_CART_BANK;
}

void c64_cart_image(const C64Cart *c, uint8_t **out, size_t *size)
{
    static const struct { uint8_t has; uint32_t offset, load_low, load_ultimax; } HALVES[2] = {
        { HAS_ROML, 0, 0x8000u, 0x8000u }, { HAS_ROMH, C64_CART_BANK, 0xA000u, 0xE000u },
    };
    bool ultimax = c->crt_exrom != 0 && c->crt_game == 0;
    uint8_t chip_type = c->type->flash ? CHIP_FLASH : CHIP_ROM;
    size_t at = CRT_HEADER;
    unsigned bank, h;
    uint8_t *p = (uint8_t *)core_alloc_zero(CRT_HEADER + (size_t)c->banks * 2u
                                            * (CHIP_HEADER + C64_CART_BANK));
    memcpy(p, CRT_SIGNATURE, 16);
    put32(p + 0x10, CRT_HEADER);
    put16(p + 0x14, c->version != 0 ? c->version : 0x0100u);
    put16(p + 0x16, c->type->id);
    p[0x18] = c->crt_exrom;
    p[0x19] = c->crt_game;
    p[0x1A] = c->crt_subtype;
    memcpy(p + 0x20, c->name, 32);
    for (bank = 0; bank < c->banks; bank++) {
        for (h = 0; h < 2u; h++) {
            const uint8_t *half = c->rom + (size_t)bank * BANK_PAIR + HALVES[h].offset;
            if ((c->present[bank] & HALVES[h].has) != 0
                || (c->type->flash && !blank(half))) {
                memcpy(p + at, "CHIP", 4);
                put32(p + at + 4, CHIP_HEADER + C64_CART_BANK);
                put16(p + at + 8, chip_type);
                put16(p + at + 10, bank);
                put16(p + at + 12, ultimax ? HALVES[h].load_ultimax : HALVES[h].load_low);
                put16(p + at + 14, C64_CART_BANK);
                memcpy(p + at + CHIP_HEADER, half, C64_CART_BANK);
                at += CHIP_HEADER + C64_CART_BANK;
            }
        }
    }
    *out = p;
    *size = at;
}

/* ---- The machine's accesses ------------------------------------------------------- */

void c64_cart_reset(C64Cart *c, EmuTime now)
{
    c->bank = 0;
    c->control = 0;
    c->extra = 0;
    c->flags = 0;
    c->active = true;
    c->nmi = false;
    c->off_at = 0;
    c->roml_writes = false;
    c->romh_writes = false;
    c->type->reset(c, now);
    c->changed = true;
}

bool c64_cart_io_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    return c->type->io_read != NULL && c->type->io_read(c, address, now, peek, value);
}

void c64_cart_io_write(C64Cart *c, uint16_t address, uint8_t value, EmuTime now)
{
    if (c->type->io_write != NULL) {
        c->type->io_write(c, address, value, now);
    }
}

bool c64_cart_read(C64Cart *c, uint16_t address, EmuTime now, bool peek, uint8_t *value)
{
    return c->type->read != NULL && c->type->read(c, address, now, peek, value);
}

void c64_cart_write(C64Cart *c, uint16_t address, uint8_t value)
{
    if (c->type->write != NULL) {
        c->type->write(c, address, value);
    }
}

bool c64_cart_freeze(C64Cart *c)
{
    return c->type->freeze != NULL && c->type->freeze(c);
}
