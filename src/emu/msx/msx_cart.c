/*
 * emu/msx/msx_cart.c - Cartridges (see msx_cart.h).
 */
#include "emu/msx/msx_cart.h"

#include "core/alloc.h"
#include "core/str.h"

#include <string.h>

#define PLAIN_MAX  0x10000u   /* the most a ROM without a mapper fills: 64 KB */
#define FIRST_HALF 2u         /* the mappers' first window: 4000h */
#define GUESS_MIN_SMALL 4u    /* up to 64 KB, a mapper only with this many writes */

/* A mapper, as data. */
typedef struct MapperSpec {
    const char *name;
    uint8_t     bank_shift;    /* 13: 8 KB banks, 14: 16 KB */
    uint8_t     windows;       /* from 4000h */
    uint16_t    reg_first, reg_last;   /* the writes that select a bank ... */
    uint16_t    reg_clear;     /* ... with these address bits clear ... */
    uint16_t    reg_set;       /* ... and these set */
    uint8_t     window_shift;  /* their window: ((address >> shift) & mask) - less */
    uint8_t     window_mask;
    uint8_t     window_less;
    uint16_t    bank_address;  /* the address bits that are the bank number's high bits */
    bool        first_fixed;   /* window 0 keeps bank 0 */
    uint8_t     mirror_low;    /* the halves seen again at 0000h, at C000h (0: none) */
    uint8_t     mirror_high;
    uint8_t     first[4];      /* the banks at reset */
    bool        scc;           /* the SCC's registers at 9800h with bank 3Fh at 9000h */
} MapperSpec;

static const MapperSpec MAPPERS[MSX_MAPPER_COUNT] = {
    { "plain", 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, false, 0, 0, { 0, 0, 0, 0 }, false },
    { "ascii8", 13, 4, 0x6000, 0x7FFF, 0x0000, 0, 11, 3, 0, 0, false, 0, 0, { 0, 0, 0, 0 },
      false },
    { "ascii16", 14, 2, 0x6000, 0x7FFF, 0x0800, 0, 12, 1, 0, 0, false, 0, 0, { 0, 0, 0, 0 },
      false },
    { "konami", 13, 4, 0x6000, 0xBFFF, 0x0000, 0, 13, 7, 2, 0, true, 2, 4, { 0, 1, 2, 3 },
      false },
    { "ascii16x", 14, 2, 0x0000, 0xFFFF, 0x0000, 0x2000, 12, 1, 0, 0x0F00, false, 4, 2,
      { 0, 0, 0, 0 }, false },
    { "konamiscc", 13, 4, 0x5000, 0xB7FF, 0x0800, 0x1000, 13, 7, 2, 0, false, 0, 0,
      { 0, 1, 2, 3 }, true },
};

#define SCC_BANK   0x3Fu      /* chosen at 9000h: the SCC's registers there */
#define SCC_WINDOW 2u
#define SCC_HALF   4u         /* 8000h-9FFFh */
#define SCC_FIRST  0x9800u

/* ASCII16-X's signature, at 10h. */
static const char ASCII16X_SIGNATURE[8] = { 'A', 'S', 'C', 'I', 'I', '1', '6', 'X' };

/* The writes (LD (nnnn),A) that point at each mapper, for msx_cart_guess. */
static const struct {
    uint16_t address;
    uint8_t  votes[MSX_MAPPER_COUNT];
} REGISTER_WRITES[] = {
    { 0x4000, { 0, 0, 0, 1 } }, { 0x6000, { 0, 1, 1, 1 } }, { 0x6800, { 0, 1, 0, 0 } },
    { 0x7000, { 0, 1, 1, 0 } }, { 0x77FF, { 0, 0, 1, 0 } }, { 0x7800, { 0, 1, 0, 0 } },
    { 0x8000, { 0, 0, 0, 1 } }, { 0xA000, { 0, 0, 0, 1 } },
    { 0x5000, { 0, 0, 0, 0, 0, 1 } }, { 0x7000, { 0, 0, 0, 0, 0, 1 } },
    { 0x9000, { 0, 0, 0, 0, 0, 1 } }, { 0xB000, { 0, 0, 0, 0, 0, 1 } },
};

/* Ties go to the first of these. */
static const MsxMapper GUESS_ORDER[] = { MSX_MAPPER_ASCII16, MSX_MAPPER_KONAMI,
                                         MSX_MAPPER_KONAMI_SCC, MSX_MAPPER_ASCII8 };

const char *msx_mapper_name(MsxMapper mapper)
{
    return mapper < MSX_MAPPER_COUNT ? MAPPERS[mapper].name : "";
}

MsxMapper msx_mapper_find(const char *name)
{
    unsigned i;
    for (i = 0; i < MSX_MAPPER_COUNT; i++) {
        if (core_str_eq_nocase(core_str_from_cstr(MAPPERS[i].name), core_str_from_cstr(name))) {
            return (MsxMapper)i;
        }
    }
    return MSX_MAPPER_COUNT;
}

MsxMapper msx_cart_guess(const uint8_t *data, size_t size)
{
    unsigned score[MSX_MAPPER_COUNT] = { 0 }, best = 0, i;
    MsxMapper mapper = MSX_MAPPER_PLAIN;
    size_t at;
    if (size <= 0x8000u) {
        return MSX_MAPPER_PLAIN;
    }
    if (memcmp(data + 0x10, ASCII16X_SIGNATURE, sizeof ASCII16X_SIGNATURE) == 0) {
        return MSX_MAPPER_ASCII16X;
    }
    for (at = 0; at + 3u <= size; at++) {
        uint16_t address;
        if (data[at] != 0x32u) {
            continue;
        }
        address = (uint16_t)(data[at + 1] | data[at + 2] << 8);
        for (i = 0; i < CORE_ARRAY_COUNT(REGISTER_WRITES); i++) {
            if (REGISTER_WRITES[i].address == address) {
                unsigned k;
                for (k = 0; k < MSX_MAPPER_COUNT; k++) {
                    score[k] += REGISTER_WRITES[i].votes[k];
                }
            }
        }
    }
    for (i = 0; i < CORE_ARRAY_COUNT(GUESS_ORDER); i++) {
        if (score[GUESS_ORDER[i]] > best) {
            best = score[GUESS_ORDER[i]];
            mapper = GUESS_ORDER[i];
        }
    }
    if (size <= PLAIN_MAX && best < GUESS_MIN_SMALL) {
        return MSX_MAPPER_PLAIN;
    }
    return best == 0 ? MSX_MAPPER_ASCII8 : mapper;
}

/* ---- The slot's halves ---------------------------------------------------------- */

/* A plain ROM's page: by its header ("AB", INIT, ..., TEXT at +8). */
static unsigned plain_page(const uint8_t *data, size_t size)
{
    unsigned init, text;
    if (size > 0x8000u) {
        return 0;
    }
    if (size > 0x4000u || data[0] != 'A' || data[1] != 'B' || size < 10u) {
        return 1;
    }
    init = data[2] | data[3] << 8;
    text = data[8] | data[9] << 8;
    return (init >= 0x8000u && init < 0xC000u) || (init == 0 && text != 0) ? 2u : 1u;
}

static void map_plain(MsxCart *c, size_t padded)
{
    unsigned half = c->plain_page * 2u, i;
    if (padded == MSX_HALF_SIZE) {   /* 8 KB: seen in both halves of its page */
        c->slot.read[half] = msx_half_base(c->rom, half);
        c->slot.read[half + 1u] = msx_half_base(c->rom, half + 1u);
        return;
    }
    for (i = 0; i < padded / MSX_HALF_SIZE; i++) {
        c->slot.read[half + i] = msx_half_base(c->rom + (size_t)i * MSX_HALF_SIZE, half + i);
    }
}

/* The windows' banks into the halves. */
static void map_banks(MsxCart *c)
{
    const MapperSpec *spec = &MAPPERS[c->mapper];
    unsigned halves = 1u << (spec->bank_shift - 13u), w, i;
    for (w = 0; w < spec->windows; w++) {
        const uint8_t *bank = c->rom + ((size_t)c->bank[w] << spec->bank_shift);
        for (i = 0; i < halves; i++) {
            unsigned half = FIRST_HALF + w * halves + i;
            c->slot.read[half] = msx_half_base(bank + (size_t)i * MSX_HALF_SIZE, half);
        }
    }
    if (spec->mirror_low != 0) {      /* the same parity: the same bases */
        c->slot.read[0] = c->slot.read[spec->mirror_low];
        c->slot.read[1] = c->slot.read[spec->mirror_low + 1u];
        c->slot.read[6] = c->slot.read[spec->mirror_high];
        c->slot.read[7] = c->slot.read[spec->mirror_high + 1u];
    }
}

/* Konami SCC: its registers seen at 9800h-9FFFh or not (the reads there the device's). */
static void set_scc_on(MsxCart *c, bool on)
{
    c->scc_on = on;
    c->slot.io[SCC_HALF] = (uint8_t)(MSX_IO_WRITE | (on ? MSX_IO_READ : 0u));
}

static int read_scc(void *device, uint16_t address, EmuTime now)
{
    const MsxCart *c = (const MsxCart *)device;
    return address >= SCC_FIRST && c->scc != NULL ? scc_read(c->scc, now, (uint8_t)address) : -1;
}

static bool write_register(void *device, uint16_t address, uint8_t value, EmuTime now)
{
    MsxCart *c = (MsxCart *)device;
    const MapperSpec *spec = &MAPPERS[c->mapper];
    unsigned window;
    if (c->scc_on && address >= SCC_FIRST && address < 0xA000u) {
        if (c->scc != NULL) {
            scc_write(c->scc, now, (uint8_t)address, value);
        }
        return false;
    }
    if (address < spec->reg_first || address > spec->reg_last || (address & spec->reg_clear) ||
        (address & spec->reg_set) != spec->reg_set) {
        return false;
    }
    window = ((address >> spec->window_shift) & spec->window_mask) - spec->window_less;
    if (window >= spec->windows || (spec->first_fixed && window == 0)) {
        return false;
    }
    c->bank[window] = (uint16_t)((value | (address & spec->bank_address)) & c->bank_mask);
    if (spec->scc && window == SCC_WINDOW) {
        set_scc_on(c, (value & SCC_BANK) == SCC_BANK);
    }
    map_banks(c);
    return true;
}

void msx_cart_reset(MsxCart *c)
{
    const MapperSpec *spec = &MAPPERS[c->mapper];
    unsigned i;
    if (c->mapper == MSX_MAPPER_PLAIN) {
        return;
    }
    for (i = 0; i < 4; i++) {
        c->bank[i] = (uint16_t)(spec->first[i] & c->bank_mask);
    }
    if (spec->scc) {
        set_scc_on(c, false);
    }
    map_banks(c);
}

uint16_t msx_cart_init(const MsxCart *c)
{
    if (c->rom == NULL || c->size < 4u || c->rom[0] != 'A' || c->rom[1] != 'B') {
        return 0;
    }
    return (uint16_t)(c->rom[2] | c->rom[3] << 8);
}

CoreStatus msx_cart_open(MsxCart *c, const uint8_t *data, size_t size, MsxMapper mapper,
                         CoreError *error)
{
    size_t unit, padded, banks;
    unsigned half;
    memset(c, 0, sizeof *c);
    if (size == 0 || size > MSX_CART_MAX) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "not a cartridge's ROM: %zu bytes (1 byte to 4 MB)", size);
    }
    c->guessed = mapper == MSX_MAPPER_GUESS;
    c->mapper = c->guessed ? msx_cart_guess(data, size) : mapper;
    if (c->mapper == MSX_MAPPER_PLAIN && size > PLAIN_MAX) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "a ROM of %zu KB needs a mapper (plain ROMs are 64 KB at most)",
                              size / 1024u);
    }
    if (c->mapper == MSX_MAPPER_PLAIN) {
        unit = size <= MSX_HALF_SIZE ? MSX_HALF_SIZE : MSX_PAGE_SIZE;
        padded = (size + unit - 1u) / unit * unit;
        banks = 1;
    } else {
        unit = (size_t)1 << MAPPERS[c->mapper].bank_shift;
        for (banks = 1; banks * unit < size; banks *= 2) {
        }
        padded = banks * unit;
    }
    c->memory = (uint8_t *)core_alloc(MSX_HALF_SIZE + padded + MSX_PAGE_SIZE);
    memset(c->memory, 0xFF, MSX_HALF_SIZE + padded + MSX_PAGE_SIZE);
    c->rom = c->memory + MSX_HALF_SIZE;
    memcpy(c->rom, data, size);
    c->size = size;
    c->padded = padded;
    c->bank_mask = (uint32_t)(banks - 1u);
    msx_slot_clear(&c->slot, c->rom + padded);
    c->slot.device = c;
    if (c->mapper == MSX_MAPPER_PLAIN) {
        c->plain_page = (uint8_t)plain_page(data, size);
        map_plain(c, padded);
        return CORE_STATUS_OK;
    }
    c->slot.write_io = write_register;
    c->slot.read_io = read_scc;
    for (half = 0; half < MSX_HALVES; half++) {
        unsigned first = half * MSX_HALF_SIZE, last = first + MSX_HALF_SIZE - 1u;
        if (first <= MAPPERS[c->mapper].reg_last && last >= MAPPERS[c->mapper].reg_first &&
            (first & MAPPERS[c->mapper].reg_set & ~0x1FFFu) ==
                (MAPPERS[c->mapper].reg_set & ~0x1FFFu)) {   /* the bits a half fixes */
            c->slot.io[half] = MSX_IO_WRITE;
        }
    }
    msx_cart_reset(c);
    return CORE_STATUS_OK;
}

void msx_cart_close(MsxCart *c)
{
    core_free(c->memory);
    memset(c, 0, sizeof *c);
}
