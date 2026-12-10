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

const SmsMapperInfo sms_mappers[SMS_MAPPER_COUNT] = {
    /* id, label, the registers and their addresses, start-up banks, fixed; the RAM: control,
     * its bits (on, bank), where, how much */
    { "none", "no mapper", { false, false, false }, { 0, 0, 0 }, { 0, 1, 2 }, 0,
      0, 0, 0, 0, 0 },
    { "sega", "Sega", { true, true, true }, { 0xFFFD, 0xFFFE, 0xFFFF }, { 0, 1, 2 }, 0x400,
      0xFFFC, 0x08, 0x04, 0x8000, 0x8000 },
    { "codemasters", "Codemasters", { true, true, true }, { 0x0000, 0x4000, 0x8000 }, { 0, 1, 0 },
      0, 0x4000, 0x80, 0, 0xA000, 0x2000 },
    { "korean", "Korean", { false, false, true }, { 0, 0, 0xA000 }, { 0, 1, 2 }, 0,
      0, 0, 0, 0, 0 },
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
    if (info->ram_size != 0 && address == info->control) {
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

/* Whether the RAM shows at `address` now. */
static bool ram_at(const SmsCart *cart, const SmsMapperInfo *info, uint16_t address)
{
    return info->ram_size != 0 && (cart->control & info->ram_on) && address >= info->ram_at &&
           address < 0xC000u;
}

/* The RAM's window as a 16 KB page's base (its bank chosen). */
static uint8_t *ram_base(SmsCart *cart, const SmsMapperInfo *info)
{
    size_t bank = (info->ram_bank & cart->control) ? SMS_BANK_SIZE : 0u;
    return sms_cart_ram(cart) + bank - (info->ram_at & (SMS_BANK_SIZE - 1u));
}

const uint8_t *sms_cart_slot(SmsCart *cart, unsigned slot, uint8_t **ram)
{
    const SmsMapperInfo *info = &sms_mappers[cart->mapper];
    *ram = NULL;
    if (!sms_cart_split(cart, slot) && ram_at(cart, info, (uint16_t)(slot * SMS_BANK_SIZE))) {
        *ram = ram_base(cart, info);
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
    return (info->ram_at & (SMS_BANK_SIZE - 1u)) != 0 && (info->ram_at >> 14) == slot &&
           (cart->control & info->ram_on);
}

const uint8_t *sms_cart_half(SmsCart *cart, uint16_t address, uint8_t **ram)
{
    const SmsMapperInfo *info = &sms_mappers[cart->mapper];
    unsigned slot = address >> 14;
    *ram = NULL;
    if (ram_at(cart, info, address)) {
        *ram = ram_base(cart, info);
        return *ram;
    }
    return cart->rom + (size_t)(cart->bank[slot] & cart->bank_mask) * SMS_BANK_SIZE;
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

SmsMapper sms_cart_guess(const uint8_t *data, size_t size)
{
    skip_copier(&data, &size);
    if (codemasters_header(data, size)) {
        return SMS_MAPPER_CODEMASTERS;
    }
    if (size > 0x8000u && korean_writes(data, size) >= KOREAN_VOTES) {
        return SMS_MAPPER_KOREAN;
    }
    return size > SMS_PLAIN_MAX ? SMS_MAPPER_SEGA : SMS_MAPPER_NONE;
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
