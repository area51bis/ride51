/*
 * emu/gb/gb_cart.c - The cartridges (see gb_cart.h).
 */
#include "emu/gb/gb_cart.h"

#include "core/alloc.h"

#include <string.h>

#define TITLE_AT    0x0134u
#define CGB_AT      0x0143u
#define TYPE_AT     0x0147u
#define ROM_SIZE_AT 0x0148u
#define RAM_SIZE_AT 0x0149u
#define CHECK_AT    0x014Du
#define GLOBAL_AT   0x014Eu
#define LOGO_AT     0x0104u
#define LOGO_SIZE   48u
#define MBC2_RAM    512u
#define MULTICART   (1024u * 1024u)        /* the MBC1M's size ... */
#define MULTI_LOGO  (0x10u * GB_ROM_BANK)  /* ... and its second game's header */

/* The registers' names, by MBC. */
#define RAMG  0
#define BANK1 1      /* MBC1; the ROM bank's low bits (MBC3, MBC5: ROMB) */
#define BANK2 2      /* MBC1; the RAM bank or the clock's register (MBC3, MBC5: RAMB) */
#define MODE  3      /* MBC1; the ROM bank's bit 8 (MBC5) */

#define RTC_HALT  0x40u
#define RTC_CARRY 0x80u
#define RTC_DH    4u
static const uint8_t RTC_MASK[GB_RTC_REGS] = { 0x3F, 0x3F, 0x1F, 0xFF, 0xC1 };

/* ---- The common parts ----------------------------------------------------------- */

static uint32_t rom_bank(const GbCart *c, unsigned bank)
{
    return (uint32_t)bank * GB_ROM_BANK & c->rom_mask;
}

static uint32_t ram_bank(const GbCart *c, unsigned bank)
{
    return c->ram_size >= GB_RAM_BANK ? (uint32_t)bank * GB_RAM_BANK % c->ram_size : 0u;
}

/* RAM enabled and there: plain, at bank `bank`. */
static void plain_ram(GbCart *c, bool enabled, unsigned bank)
{
    c->ram_plain = enabled && c->ram_size >= GB_RAM_BANK;
    c->ramx = ram_bank(c, bank);
}

static uint8_t ram_none(GbCart *c, uint16_t address, EmuTime now)
{
    CORE_UNUSED(c);
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return 0xFF;
}

static void ram_ignore(GbCart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(c);
    CORE_UNUSED(address);
    CORE_UNUSED(value);
    CORE_UNUSED(now);
}

/* ---- None ----------------------------------------------------------------------- */

static void none_reset(GbCart *c)
{
    c->rom0 = 0;
    c->romx = rom_bank(c, 1);
    plain_ram(c, true, 0);
}

/* ---- MBC1 ----------------------------------------------------------------------- */

static void mbc1_map(GbCart *c)
{
    unsigned bank1 = c->reg[BANK1] ? c->reg[BANK1] : 1u;
    unsigned shift = c->multicart ? 4u : 5u, mode = c->reg[MODE];
    if (c->multicart) {
        bank1 &= 0x0Fu;
    }
    c->rom0 = rom_bank(c, mode ? (unsigned)c->reg[BANK2] << shift : 0u);
    c->romx = rom_bank(c, (unsigned)c->reg[BANK2] << shift | bank1);
    plain_ram(c, c->reg[RAMG], mode ? c->reg[BANK2] : 0u);
}

static void mbc1_reset(GbCart *c)
{
    memset(c->reg, 0, sizeof c->reg);
    mbc1_map(c);
}

static void mbc1_write(GbCart *c, uint16_t address, uint8_t value, EmuTime now)
{
    static const uint8_t MASK[4] = { 0x0F, 0x1F, 0x03, 0x01 };
    unsigned reg = address >> 13;
    CORE_UNUSED(now);
    value &= MASK[reg];
    c->reg[reg] = reg == RAMG ? (uint8_t)(value == 0x0Au) : value;
    mbc1_map(c);
}

/* ---- MBC2 ----------------------------------------------------------------------- */

static void mbc2_map(GbCart *c)
{
    c->rom0 = 0;
    c->romx = rom_bank(c, c->reg[BANK1] ? c->reg[BANK1] : 1u);
    c->ram_plain = false;
}

static void mbc2_reset(GbCart *c)
{
    memset(c->reg, 0, sizeof c->reg);
    mbc2_map(c);
}

static void mbc2_write(GbCart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    if (address >= 0x4000u) {
        return;
    }
    if (address & 0x0100u) {
        c->reg[BANK1] = (uint8_t)(value & 0x0Fu);
    } else {
        c->reg[RAMG] = (uint8_t)((value & 0x0Fu) == 0x0Au);
    }
    mbc2_map(c);
}

static uint8_t mbc2_ram_read(GbCart *c, uint16_t address, EmuTime now)
{
    CORE_UNUSED(now);
    return c->reg[RAMG] ? (uint8_t)(0xF0u | c->ram[address & (MBC2_RAM - 1u)]) : 0xFFu;
}

static void mbc2_ram_write(GbCart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    if (c->reg[RAMG]) {
        c->ram[address & (MBC2_RAM - 1u)] = (uint8_t)(value & 0x0Fu);
    }
}

/* ---- The MBC3's clock ------------------------------------------------------------- */

static bool rtc_valid(const uint8_t *r)
{
    return r[0] < 60u && r[1] < 60u && r[2] < 24u;
}

/* One second on: each field carries at its limit; a field past it counts to its bits'
 * end and wraps without a carry. */
static void rtc_tick(uint8_t *r)
{
    unsigned day;
    r[0] = (uint8_t)((r[0] + 1u) & 0x3Fu);
    if (r[0] != 60u) {
        return;
    }
    r[0] = 0;
    r[1] = (uint8_t)((r[1] + 1u) & 0x3Fu);
    if (r[1] != 60u) {
        return;
    }
    r[1] = 0;
    r[2] = (uint8_t)((r[2] + 1u) & 0x1Fu);
    if (r[2] != 24u) {
        return;
    }
    r[2] = 0;
    day = ((unsigned)(r[RTC_DH] & 1u) << 8 | r[3]) + 1u;
    if (day > 0x1FFu) {
        day = 0;
        r[RTC_DH] |= RTC_CARRY;
    }
    r[3] = (uint8_t)day;
    r[RTC_DH] = (uint8_t)((r[RTC_DH] & ~1u) | (day >> 8));
}

/* `seconds` on: one at a time while a field is past its limit, then at once. */
static void rtc_add(uint8_t *r, uint64_t seconds)
{
    uint64_t total, days;
    while (seconds > 0 && !rtc_valid(r)) {
        rtc_tick(r);
        seconds--;
    }
    if (seconds == 0) {
        return;
    }
    days = (unsigned)(r[RTC_DH] & 1u) << 8 | r[3];
    total = ((days * 24u + r[2]) * 60u + r[1]) * 60u + r[0] + seconds;
    r[0] = (uint8_t)(total % 60u);
    r[1] = (uint8_t)(total / 60u % 60u);
    r[2] = (uint8_t)(total / 3600u % 24u);
    days = total / 86400u;
    if (days > 0x1FFu) {
        r[RTC_DH] |= RTC_CARRY;
        days &= 0x1FFu;
    }
    r[3] = (uint8_t)days;
    r[RTC_DH] = (uint8_t)((r[RTC_DH] & ~1u) | (unsigned)(days >> 8));
}

/* The clock counted to `now`. */
static void rtc_sync(GbRtc *rtc, EmuTime now)
{
    uint64_t dots;
    if (now <= rtc->at) {
        return;
    }
    dots = now - rtc->at;
    rtc->at = now;
    if (rtc->reg[RTC_DH] & RTC_HALT) {
        return;
    }
    dots += rtc->sub;
    rtc->sub = (uint32_t)(dots % GB_DOTS_HZ);
    rtc_add(rtc->reg, dots / GB_DOTS_HZ);
}

void gb_cart_retime(GbCart *c, EmuTime from, EmuTime to)
{
    if (c->has_rtc) {
        rtc_sync(&c->rtc, from);
        c->rtc.at = to;
    }
}

/* ---- MBC3 ----------------------------------------------------------------------- */

static void mbc3_map(GbCart *c)
{
    c->rom0 = 0;
    c->romx = rom_bank(c, c->reg[BANK1] ? c->reg[BANK1] : 1u);
    plain_ram(c, c->reg[RAMG] && c->reg[BANK2] < 4u, c->reg[BANK2]);
}

static void mbc3_reset(GbCart *c)
{
    memset(c->reg, 0, sizeof c->reg);
    c->rtc.latch = 0xFF;
    mbc3_map(c);
}

static void mbc3_write(GbCart *c, uint16_t address, uint8_t value, EmuTime now)
{
    switch (address >> 13) {
    case 0: c->reg[RAMG] = (uint8_t)((value & 0x0Fu) == 0x0Au); break;
    case 1: c->reg[BANK1] = (uint8_t)(value & 0x7Fu); break;
    case 2: c->reg[BANK2] = (uint8_t)(value & 0x0Fu); break;
    default:
        if (c->rtc.latch == 0 && value == 1u && c->has_rtc) {
            rtc_sync(&c->rtc, now);
            memcpy(c->rtc.latched, c->rtc.reg, sizeof c->rtc.latched);
        }
        c->rtc.latch = value;
        break;
    }
    mbc3_map(c);
}

/* The clock's register selected (08h-0Ch), or -1. */
static int rtc_selected(const GbCart *c)
{
    unsigned sel = c->reg[BANK2];
    return c->has_rtc && c->reg[RAMG] && sel >= 8u && sel <= 0x0Cu ? (int)(sel - 8u) : -1;
}

static uint8_t mbc3_ram_read(GbCart *c, uint16_t address, EmuTime now)
{
    int reg = rtc_selected(c);
    CORE_UNUSED(address);
    CORE_UNUSED(now);
    return reg >= 0 ? (uint8_t)(c->rtc.latched[reg] & RTC_MASK[reg]) : 0xFFu;
}

static void mbc3_ram_write(GbCart *c, uint16_t address, uint8_t value, EmuTime now)
{
    int reg = rtc_selected(c);
    CORE_UNUSED(address);
    if (reg < 0) {
        return;
    }
    rtc_sync(&c->rtc, now);
    c->rtc.reg[reg] = (uint8_t)(value & RTC_MASK[reg]);
    if (reg == 0) {
        c->rtc.sub = 0;                      /* the seconds written: the divider cleared */
    }
}

/* ---- MBC5 ----------------------------------------------------------------------- */

static void mbc5_map(GbCart *c)
{
    unsigned ramb = c->rumble ? c->reg[BANK2] & 7u : c->reg[BANK2];
    c->rom0 = 0;
    c->romx = rom_bank(c, (unsigned)c->reg[MODE] << 8 | c->reg[BANK1]);
    c->motor = c->rumble && (c->reg[BANK2] & 8u) != 0;
    plain_ram(c, c->reg[RAMG], ramb);
}

static void mbc5_reset(GbCart *c)
{
    memset(c->reg, 0, sizeof c->reg);
    c->reg[BANK1] = 1;
    mbc5_map(c);
}

static void mbc5_write(GbCart *c, uint16_t address, uint8_t value, EmuTime now)
{
    CORE_UNUSED(now);
    switch (address >> 12) {
    case 0: case 1: c->reg[RAMG] = (uint8_t)(value == 0x0Au); break;
    case 2: c->reg[BANK1] = value; break;
    case 3: c->reg[MODE] = (uint8_t)(value & 1u); break;
    case 4: case 5: c->reg[BANK2] = (uint8_t)(value & 0x0Fu); break;
    default: return;
    }
    mbc5_map(c);
}

/* ---- The table ------------------------------------------------------------------ */

static const GbMbc MBC_NONE = { "ROM", none_reset, NULL, ram_none, ram_ignore };
static const GbMbc MBC_1 = { "MBC1", mbc1_reset, mbc1_write, ram_none, ram_ignore };
static const GbMbc MBC_2 = { "MBC2", mbc2_reset, mbc2_write, mbc2_ram_read, mbc2_ram_write };
static const GbMbc MBC_3 = { "MBC3", mbc3_reset, mbc3_write, mbc3_ram_read, mbc3_ram_write };
static const GbMbc MBC_5 = { "MBC5", mbc5_reset, mbc5_write, ram_none, ram_ignore };

#define T_RAM    0x01u
#define T_BATT   0x02u
#define T_RTC    0x04u
#define T_RUMBLE 0x08u

/* The header's types: the MBC and what the board has. */
static const struct {
    uint8_t      type;
    uint8_t      flags;
    const GbMbc *mbc;
} TYPES[] = {
    { 0x00, 0, &MBC_NONE },
    { 0x01, 0, &MBC_1 }, { 0x02, T_RAM, &MBC_1 }, { 0x03, T_RAM | T_BATT, &MBC_1 },
    { 0x05, 0, &MBC_2 }, { 0x06, T_BATT, &MBC_2 },
    { 0x08, T_RAM, &MBC_NONE }, { 0x09, T_RAM | T_BATT, &MBC_NONE },
    { 0x0F, T_RTC | T_BATT, &MBC_3 }, { 0x10, T_RTC | T_RAM | T_BATT, &MBC_3 },
    { 0x11, 0, &MBC_3 }, { 0x12, T_RAM, &MBC_3 }, { 0x13, T_RAM | T_BATT, &MBC_3 },
    { 0x19, 0, &MBC_5 }, { 0x1A, T_RAM, &MBC_5 }, { 0x1B, T_RAM | T_BATT, &MBC_5 },
    { 0x1C, T_RUMBLE, &MBC_5 }, { 0x1D, T_RUMBLE | T_RAM, &MBC_5 },
    { 0x1E, T_RUMBLE | T_RAM | T_BATT, &MBC_5 },
};

/* The header's RAM sizes (0149h). */
static const uint32_t RAM_SIZES[6] = { 0, 0x800, 0x2000, 0x8000, 0x20000, 0x10000 };

/* ---- API ------------------------------------------------------------------------ */

static uint32_t round_up(size_t size)
{
    uint32_t p = 2u * GB_ROM_BANK;
    while (p < size) {
        p <<= 1;
    }
    return p;
}

static void read_header(GbCart *c, const uint8_t *bytes)
{
    unsigned i, sum = 0, global = 0;
    for (i = 0; i < 16u && bytes[TITLE_AT + i] >= 0x20u && bytes[TITLE_AT + i] < 0x7Fu; i++) {
        c->title[i] = (char)bytes[TITLE_AT + i];
    }
    c->title[i] = '\0';
    c->cgb = bytes[CGB_AT];
    for (i = TITLE_AT; i < CHECK_AT; i++) {
        sum = sum - bytes[i] - 1u;
    }
    c->header_ok = (uint8_t)sum == bytes[CHECK_AT];
    for (i = 0; i < c->rom_size; i++) {
        global += i == GLOBAL_AT || i == GLOBAL_AT + 1u ? 0u : bytes[i];
    }
    c->global_ok = (uint16_t)global == (bytes[GLOBAL_AT] << 8 | bytes[GLOBAL_AT + 1u]);
}

CoreStatus gb_cart_open(GbCart *c, const uint8_t *bytes, size_t size, CoreError *err)
{
    uint32_t i, rom;
    unsigned flags = 0;
    const GbMbc *mbc = NULL;
    memset(c, 0, sizeof *c);
    if (size < GB_HEADER_END) {
        return core_error_set(err, CORE_STATUS_PARSE_ERROR,
                              "%zu bytes: too short for a Game Boy cartridge", size);
    }
    if (size > GB_CART_MAX) {
        return core_error_set(err, CORE_STATUS_UNSUPPORTED, "%zu bytes: more than 8 MB", size);
    }
    c->type = bytes[TYPE_AT];
    for (i = 0; i < CORE_ARRAY_COUNT(TYPES); i++) {
        if (TYPES[i].type == c->type) {
            mbc = TYPES[i].mbc;
            flags = TYPES[i].flags;
        }
    }
    if (mbc == NULL) {
        return core_error_set(err, CORE_STATUS_UNSUPPORTED,
                              "the cartridge's type %02Xh is not supported", c->type);
    }
    c->mbc = mbc;
    c->battery = (flags & T_BATT) != 0;
    c->has_rtc = (flags & T_RTC) != 0;
    c->rumble = (flags & T_RUMBLE) != 0;
    c->rom_size = (uint32_t)size;
    rom = round_up(size);
    c->rom = (uint8_t *)core_alloc(rom);
    c->rom_mask = rom - 1u;
    for (i = 0; i < rom; i += c->rom_size) {
        memcpy(c->rom + i, bytes, CORE_MIN(c->rom_size, rom - i));
    }
    read_header(c, bytes);
    if (mbc == &MBC_2) {
        c->ram_size = MBC2_RAM;
    } else if ((flags & T_RAM) && bytes[RAM_SIZE_AT] < CORE_ARRAY_COUNT(RAM_SIZES)) {
        c->ram_size = RAM_SIZES[bytes[RAM_SIZE_AT]];
    }
    if (c->ram_size != 0) {
        c->ram = (uint8_t *)core_alloc_zero(c->ram_size);
    }
    c->multicart = mbc == &MBC_1 && size == MULTICART &&
                   memcmp(bytes + LOGO_AT, bytes + MULTI_LOGO + LOGO_AT, LOGO_SIZE) == 0;
    gb_cart_reset(c);
    return CORE_STATUS_OK;
}

void gb_cart_close(GbCart *c)
{
    core_free(c->rom);
    core_free(c->ram);
    memset(c, 0, sizeof *c);
}

void gb_cart_reset(GbCart *c)
{
    c->motor = false;
    c->mbc->reset(c);
}

size_t gb_cart_kept_size(const GbCart *c)
{
    if (!c->battery) {
        return 0;
    }
    return c->ram_size + (c->has_rtc ? GB_RTC_KEPT : 0u);
}

static void put32(uint8_t *at, uint32_t v)
{
    at[0] = (uint8_t)v;
    at[1] = (uint8_t)(v >> 8);
    at[2] = (uint8_t)(v >> 16);
    at[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *at)
{
    return (uint32_t)at[0] | (uint32_t)at[1] << 8 | (uint32_t)at[2] << 16 |
           (uint32_t)at[3] << 24;
}

void gb_cart_kept(GbCart *c, uint8_t *out, EmuTime now, uint64_t unix_time)
{
    unsigned i;
    if (c->ram_size != 0) {
        memcpy(out, c->ram, c->ram_size);
    }
    if (!c->has_rtc) {
        return;
    }
    out += c->ram_size;
    rtc_sync(&c->rtc, now);
    for (i = 0; i < GB_RTC_REGS; i++) {
        put32(out + 4u * i, c->rtc.reg[i]);
        put32(out + 20u + 4u * i, c->rtc.latched[i]);
    }
    put32(out + 40u, (uint32_t)unix_time);
    put32(out + 44u, (uint32_t)(unix_time >> 32));
}

bool gb_cart_take_kept(GbCart *c, const uint8_t *bytes, size_t size, EmuTime now,
                       uint64_t unix_time)
{
    unsigned i;
    uint64_t saved;
    if (!c->battery || (size != c->ram_size && size != gb_cart_kept_size(c))) {
        return false;
    }
    if (c->ram_size != 0) {
        memcpy(c->ram, bytes, c->ram_size);
    }
    if (!c->has_rtc || size == c->ram_size) {
        return true;
    }
    bytes += c->ram_size;
    for (i = 0; i < GB_RTC_REGS; i++) {
        c->rtc.reg[i] = (uint8_t)(get32(bytes + 4u * i) & RTC_MASK[i]);
        c->rtc.latched[i] = (uint8_t)(get32(bytes + 20u + 4u * i) & RTC_MASK[i]);
    }
    saved = get32(bytes + 40u) | (uint64_t)get32(bytes + 44u) << 32;
    c->rtc.at = now;
    c->rtc.sub = 0;
    if (unix_time > saved && !(c->rtc.reg[RTC_DH] & RTC_HALT)) {
        rtc_add(c->rtc.reg, unix_time - saved);
    }
    return true;
}
