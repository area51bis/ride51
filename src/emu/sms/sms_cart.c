/*
 * emu/sms/sms_cart.c - Cartridges and cards (see sms_cart.h).
 */
#include "emu/sms/sms_cart.h"

#include "fileformat/sms/fmt_sms_rom.h"
#include "core/alloc.h"
#include "core/bytes.h"
#include "core/str.h"

#include <string.h>

#define COPIER_HEADER 512u
#define KOREAN_VOTES  2u          /* writes to A000h that make a ROM Korean */
#define DAHJEE_VOTES  10u         /* writes to its RAM that make a ROM Dahjee's (more than) */

#define NO_REGS { false, false, false }, { 0, 0, 0 }, { 0, 1, 2 }, 0

const SmsMapperInfo sms_mappers[SMS_MAPPER_COUNT] = {
    /* id, label, the registers and their addresses, start-up banks, fixed; the RAM: control,
     * its bits (on, bank), its window below C000h, its size, at C000h (its byte, the mirror's
     * mask), battery */
    { "none", "no mapper", NO_REGS, 0, 0, 0, 0, 0, 0, 0, 0, false },
    { "sega", "Sega", { true, true, true }, { 0xFFFD, 0xFFFE, 0xFFFF }, { 0, 1, 2 }, 0x400,
      0xFFFC, 0x08, 0x04, 0x8000, 0xC000, 0x8000, 0, 0, true },
    { "codemasters", "Codemasters", { true, true, true }, { 0x0000, 0x4000, 0x8000 }, { 0, 1, 0 },
      0, 0x4000, 0x80, 0, 0xA000, 0xC000, 0x2000, 0, 0, true },
    { "korean", "Korean", { false, false, true }, { 0, 0, 0xA000 }, { 0, 1, 2 }, 0,
      0, 0, 0, 0, 0, 0, 0, 0, false },
    { "castle", "The Castle", NO_REGS, 0, 0, 0, 0x8000, 0xA000, 0x2000, 0, 0, false },
    { "othello", "Othello", NO_REGS, 0, 0, 0, 0x8000, 0xA000, 0x0800, 0, 0, false },
    { "basic", "BASIC Level 3", NO_REGS, 0, 0, 0, 0x8000, 0xC000, 0x8000, 0x4000, 0x3FFF,
      false },
    { "music", "Music Editor", NO_REGS, 0, 0, 0, 0x8000, 0xA000, 0x2800, 0x2000, 0x07FF,
      false },
    { "dahjee-a", "Dahjee A", NO_REGS, 0, 0, 0, 0x2000, 0x4000, 0x2400, 0x2000, 0x03FF, false },
    { "dahjee-b", "Dahjee B", NO_REGS, 0, 0, 0, 0, 0, 0x2000, 0, 0x1FFF, false },
    { "megacart", "MegaCart", NO_REGS, 0, 0, 0, 0, 0, 0, 0, 0, false },
};

/* The texts that tell the SG-1000's and SC-3000's cartridges with RAM (MAME's sega8_slot). */
static const struct {
    SmsMapper   mapper;
    uint16_t    at;
    const char *text;
} SIGNED[] = {
    { SMS_MAPPER_CASTLE, 0x1CC3, "ASCII 1986" },
    { SMS_MAPPER_BASIC, 0x6A20, "SC-3000 BASIC Level 3 ver 1.0" },
    { SMS_MAPPER_MUSIC, 0x0841, "PIANO" },
    { SMS_MAPPER_MUSIC, 0x0841, "music" },
};

static unsigned round_banks(size_t size)
{
    unsigned banks = 1;
    while ((size_t)banks * SMS_BANK_SIZE < size) {
        banks <<= 1;
    }
    return banks;
}

/* The ROM without a copier's header (a size of 16 KB x n + 512). */
static void skip_copier(const uint8_t **data, size_t *size)
{
    if (*size > COPIER_HEADER && (*size % SMS_BANK_SIZE) == COPIER_HEADER) {
        *data += COPIER_HEADER;
        *size -= COPIER_HEADER;
    }
}

CoreStatus sms_cart_open(SmsCart *cart, const uint8_t *data, size_t size, SmsMapper mapper,
                         bool card, CoreError *err)
{
    unsigned banks;
    size_t total, at;
    memset(cart, 0, sizeof *cart);
    skip_copier(&data, &size);
    if (size == 0 || size > SMS_CART_MAX) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "a ROM of %zu bytes (up to %u)", size,
                       SMS_CART_MAX);
        return CORE_STATUS_INVALID_ARGUMENT;
    }
    if (card && size > SMS_CARD_MAX) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "a card of %zu bytes (up to 32 KB)",
                       size);
        return CORE_STATUS_INVALID_ARGUMENT;
    }
    if (card) {
        mapper = SMS_MAPPER_NONE;
    }
    cart->guessed = mapper == SMS_MAPPER_GUESS;
    if (cart->guessed) {
        mapper = sms_cart_guess(data, size);
    }
    if (mapper == SMS_MAPPER_NONE && size > SMS_PLAIN_MAX) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                       "a ROM of %zu bytes needs a mapper (up to 48 KB without one)", size);
        return CORE_STATUS_INVALID_ARGUMENT;
    }
    banks = round_banks(size);
    total = (size_t)banks * SMS_BANK_SIZE;
    cart->rom = (uint8_t *)core_alloc(total);
    for (at = 0; at < total; at += size) {   /* repeated, as the address lines do */
        memcpy(cart->rom + at, data, CORE_MIN(size, total - at));
    }
    cart->size = size;
    cart->bank_mask = banks - 1u;
    cart->mapper = mapper;
    cart->card = card;
    sms_cart_reset(cart);
    return CORE_STATUS_OK;
}

void sms_cart_close(SmsCart *cart)
{
    core_free(cart->rom);
    memset(cart, 0, sizeof *cart);
}

void sms_cart_reset(SmsCart *cart)
{
    const SmsMapperInfo *info = &sms_mappers[cart->mapper];
    unsigned i;
    for (i = 0; i < 3; i++) {
        cart->bank[i] = info->start[i];
    }
    cart->control = 0;
}

bool sms_cart_write(SmsCart *cart, uint16_t address, uint8_t value)
{
    const SmsMapperInfo *info = &sms_mappers[cart->mapper];
    bool taken = false;
    unsigned i;
    if (info->control != 0 && address == info->control) {
        cart->control = value;
        cart->ram_used |= (value & info->ram_on) != 0;
        value &= (uint8_t)~info->ram_on;        /* a bank's register too: the rest its bank */
        taken = true;
    }
    for (i = 0; i < 3; i++) {
        if (info->has_reg[i] && address == info->reg[i]) {
            cart->bank[i] = value;
            return true;
        }
    }
    return taken;
}

bool sms_cart_watches(const SmsCart *cart, unsigned slot)
{
    const SmsMapperInfo *info = &sms_mappers[cart->mapper];
    unsigned i;
    for (i = 0; i < 3; i++) {
        if (info->has_reg[i] && (info->reg[i] >> 14) == slot) {
            return true;
        }
    }
    return false;
}

/* Whether the RAM is on now (always, without a control register). */
static bool ram_shown(const SmsCart *cart, const SmsMapperInfo *info)
{
    return info->ram_size != 0 && (info->control == 0 || (cart->control & info->ram_on));
}

/* Whether the RAM shows at `address` (below C000h) now. */
static bool ram_at(const SmsCart *cart, const SmsMapperInfo *info, uint16_t address)
{
    return ram_shown(cart, info) && address >= info->ram_at && address < info->ram_end;
}

/* The mask of the RAM's offsets in its window: a RAM smaller than it mirrored. */
static uint16_t window_mask(const SmsMapperInfo *info)
{
    unsigned size = CORE_MIN(CORE_MIN((unsigned)info->ram_size, SMS_BANK_SIZE),
                             (unsigned)(info->ram_end - info->ram_at));
    return (uint16_t)(size - 1u);
}

/* Address `address`'s byte of the RAM's window as a 16 KB page's base (its bank chosen). */
static uint8_t *ram_base(SmsCart *cart, const SmsMapperInfo *info, uint16_t address)
{
    size_t bank = (info->ram_bank & cart->control) ? SMS_BANK_SIZE : 0u;
    return sms_cart_ram(cart) + bank + ((address - info->ram_at) & window_mask(info)) -
           (address & (SMS_BANK_SIZE - 1u));
}

const uint8_t *sms_cart_slot(SmsCart *cart, unsigned slot, uint8_t **ram)
{
    const SmsMapperInfo *info = &sms_mappers[cart->mapper];
    uint16_t start = (uint16_t)(slot * SMS_BANK_SIZE);
    *ram = NULL;
    if (!sms_cart_split(cart, slot) && ram_at(cart, info, start)) {
        *ram = ram_base(cart, info, start);
        return *ram;
    }
    return cart->rom + (size_t)(cart->bank[slot] & cart->bank_mask) * SMS_BANK_SIZE;
}

long sms_cart_rom_offset(const SmsCart *cart, uint16_t address)
{
    const SmsMapperInfo *info = &sms_mappers[cart->mapper];
    if (address >= 0xC000u || ram_at(cart, info, address)) {
        return -1;
    }
    if (address < info->fixed) {
        return address;
    }
    return (long)((cart->bank[address >> 14] & cart->bank_mask) * SMS_BANK_SIZE +
                  (address & (SMS_BANK_SIZE - 1u)));
}

bool sms_cart_split(const SmsCart *cart, unsigned slot)
{
    const SmsMapperInfo *info = &sms_mappers[cart->mapper];
    unsigned start = slot * SMS_BANK_SIZE, end = start + SMS_BANK_SIZE;
    bool whole;
    if (!ram_shown(cart, info) || info->ram_at >= end || info->ram_end <= start) {
        return false;
    }
    whole = info->ram_at <= start && info->ram_end >= end &&
            window_mask(info) == SMS_BANK_SIZE - 1u;
    return !whole;
}

const uint8_t *sms_cart_half(SmsCart *cart, uint16_t address, uint8_t **ram)
{
    const SmsMapperInfo *info = &sms_mappers[cart->mapper];
    unsigned slot = address >> 14;
    *ram = NULL;
    if (ram_at(cart, info, address)) {
        *ram = ram_base(cart, info, address);
        return *ram;
    }
    return cart->rom + (size_t)(cart->bank[slot] & cart->bank_mask) * SMS_BANK_SIZE;
}

uint8_t *sms_cart_high(SmsCart *cart, uint16_t address)
{
    const SmsMapperInfo *info = &sms_mappers[cart->mapper];
    if (info->high_mask == 0 || !ram_shown(cart, info)) {
        return NULL;
    }
    return sms_cart_ram(cart) + info->high_at + (address & info->high_mask) -
           (address & (SMS_BANK_SIZE - 1u));
}

/* Codemasters' header at 7FE0h: its checksum at 7FE6h and the checksum's complement (to
 * 10000h) at 7FE8h. */
static bool codemasters_header(const uint8_t *data, size_t size)
{
    unsigned sum, complement;
    if (size < 0x8000u) {
        return false;
    }
    sum = core_get_le16(data + 0x7FE6u);
    complement = core_get_le16(data + 0x7FE8u);
    return sum + complement == 0x10000u;
}

/* LD (A000h),A: 32h 00h A0h. */
static unsigned korean_writes(const uint8_t *data, size_t size)
{
    unsigned votes = 0;
    size_t i;
    for (i = 0; i + 2u < size; i++) {
        if (data[i] == 0x32u && data[i + 1u] == 0x00u && data[i + 2u] == 0xA0u) {
            votes++;
        }
    }
    return votes;
}

/* Dahjee's RAM cartridges (MAME's): 2000h-3FFFh empty (FFh) and more than DAHJEE_VOTES
 * writes (LD (nn),A) to it or D000h-FFFFh, type B if more to the latter. */
static SmsMapper dahjee(const uint8_t *data, size_t size)
{
    unsigned low = 0, high = 0;
    size_t i;
    if (size < 0x8000u) {
        return SMS_MAPPER_NONE;
    }
    for (i = 0x2000u; i < 0x4000u; i++) {
        if (data[i] != 0xFFu) {
            return SMS_MAPPER_NONE;
        }
    }
    for (i = 0; i + 2u < 0x8000u; i++) {
        unsigned at = core_get_le16(data + i + 1u);
        if (data[i] == 0x32u) {
            low += at >= 0x2000u && at < 0x4000u;
            high += at >= 0xD000u;
        }
    }
    if (low + high <= DAHJEE_VOTES) {
        return SMS_MAPPER_NONE;
    }
    return high > low ? SMS_MAPPER_DAHJEE_B : SMS_MAPPER_DAHJEE_A;
}

/* A cartridge with RAM told by its text (SIGNED), or SMS_MAPPER_NONE. */
static SmsMapper signed_rom(const uint8_t *data, size_t size)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(SIGNED); i++) {
        size_t n = strlen(SIGNED[i].text);
        if (size >= SIGNED[i].at + n && memcmp(data + SIGNED[i].at, SIGNED[i].text, n) == 0) {
            return SIGNED[i].mapper;
        }
    }
    return SMS_MAPPER_NONE;
}

SmsMapper sms_cart_guess(const uint8_t *data, size_t size)
{
    SmsMapper found;
    skip_copier(&data, &size);
    found = signed_rom(data, size);
    if (found == SMS_MAPPER_NONE) {
        found = dahjee(data, size);
    }
    if (found != SMS_MAPPER_NONE) {
        return found;
    }
    if (codemasters_header(data, size)) {
        return SMS_MAPPER_CODEMASTERS;
    }
    if (size > 0x8000u && korean_writes(data, size) >= KOREAN_VOTES) {
        return SMS_MAPPER_KOREAN;
    }
    return size > SMS_PLAIN_MAX ? SMS_MAPPER_SEGA : SMS_MAPPER_NONE;
}

#define COLECO_PLAIN_MAX 0x8000u   /* a ColecoVision's cartridge without banks: 8000h-FFFFh */

SmsMapper sms_cart_guess_coleco(size_t size)
{
    return size > COLECO_PLAIN_MAX ? SMS_MAPPER_MEGACART : SMS_MAPPER_NONE;
}

SmsMapper sms_mapper_find(const char *id)
{
    unsigned i;
    for (i = 0; i < SMS_MAPPER_COUNT; i++) {
        if (core_str_eq_nocase(core_str_from_cstr(sms_mappers[i].id), core_str_from_cstr(id))) {
            return (SmsMapper)i;
        }
    }
    return SMS_MAPPER_COUNT;
}

bool sms_cart_header(const SmsCart *cart, unsigned *region, bool *checksum_ok)
{
    static const uint16_t PLACES[3] = { 0x7FF0, 0x3FF0, 0x1FF0 };
    unsigned i;
    for (i = 0; i < 3; i++) {
        const uint8_t *h = cart->rom + PLACES[i];
        if (cart->size < (size_t)PLACES[i] + 16u || memcmp(h, "TMR SEGA", 8) != 0) {
            continue;
        }
        *region = h[15] >> 4;
        *checksum_ok = fmt_sms_rom_checksum(cart->rom, cart->size, PLACES[i]) ==
                       core_get_le16(h + 10);
        return true;
    }
    return false;
}
