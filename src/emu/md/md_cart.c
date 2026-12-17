/*
 * emu/md/md_cart.c - Cartridges (see md_cart.h).
 */
#include "emu/md/md_cart.h"

#include "core/alloc.h"
#include "emu/md/md_model.h"

#include <string.h>

#define PAGE           0x1000u
#define SMD_BLOCK      0x4000u
#define HEADER         0x100u     /* "SEGA" */
#define H_TITLE_JAPAN  0x120u
#define H_TITLE        0x150u
#define H_SERIAL       0x180u     /* "GM T-50176 -00" */
#define H_SERIAL_SIZE  14u
#define H_CHECKSUM     0x18Eu
#define H_STACK        0x000u     /* the initial stack pointer: tells some serials apart */
#define H_SRAM         0x1B0u     /* "RA", the type, 20h, the first and last addresses */
#define H_REGION       0x1F0u
#define H_END          0x200u
#define SRAM_BATTERY   0x40u      /* the type's bits */
#define SRAM_BUS       0x18u
#define SRAM_MAX       0x10000u
#define SRAM_EEPROM    0xE8u      /* the type of a serial EEPROM */

static const MdEepromWiring WIRINGS[MD_EEPROM_BOARD_COUNT] = {
    { 0, 0, 0, 0, 0, 0, 0, false, false, 0 },
    { 0x200000u, 0x3FFFFFu, 0x200000u, 0x3FFFFFu, 1, 0, 0, true, false, 0 },
    { 0x200000u, 0x3FFFFFu, 0x200000u, 0x3FFFFFu, 6, 7, 7, true, false, 0 },
    { 0x200000u, 0x3FFFFFu, 0x200000u, 0x3FFFFFu, 1, 0, 1, false, false, 0 },
    { 0x200000u, 0x2FFFFFu, 0x200000u, 0x2FFFFFu, 0, 0, 0, false, true, 0 },
    { 0x300000u, 0x37FFFFu, 0x380000u, 0x3FFFFFu, 1, 0, 7, false, false, 0 },
};

/* A game by a part of its serial, and its header's checksum and initial stack pointer
 * where serials repeat (0: any). */
typedef struct KnownGame {
    const char *serial;
    uint16_t    checksum;
    uint32_t    stack;
} KnownGame;

/* The games whose boards the header leaves out. */
typedef struct KnownEeprom {
    KnownGame     game;
    MdEepromBoard board;
    Ee24Type      type;
    bool          not_with_sram;   /* a copy patched to SRAM ("RA") left so */
} KnownEeprom;

static const KnownEeprom EEPROMS[] = {
    { { "T-50176", 0, 0 }, MD_EEPROM_EA, EE24_X24C01, false }, /* Rings of Power */
    { { "T-50396", 0, 0 }, MD_EEPROM_EA, EE24_X24C01, false }, /* NHLPA Hockey '93 */
    { { "T-50446", 0, 0 }, MD_EEPROM_EA, EE24_X24C01, false }, /* John Madden Football '93 */
    { { "T-50516", 0, 0 }, MD_EEPROM_EA, EE24_X24C01, false }, /* its Championship Edition */
    { { "T-50606", 0, 0 }, MD_EEPROM_EA, EE24_X24C01, false }, /* Bill Walsh College Football */
    { { " T-12046", 0, 0 }, MD_EEPROM_SEGA, EE24_X24C01, true }, /* Mega Man: The Wily Wars */
    { { " T-12053", 0, 0 }, MD_EEPROM_SEGA, EE24_X24C01, true }, /* Rockman Mega World */
    { { "MK-1215", 0, 0 }, MD_EEPROM_SEGA, EE24_X24C01, false }, /* Evander Holyfield's Boxing */
    { { "MK-1228", 0, 0 }, MD_EEPROM_SEGA, EE24_X24C01, false }, /* Greatest Heavyweights */
    { { "G-5538", 0, 0 }, MD_EEPROM_SEGA, EE24_X24C01, false }, /* its Japanese one */
    { { "PR-1993", 0, 0 }, MD_EEPROM_SEGA, EE24_X24C01, false }, /* its prototype */
    { { " G-4060", 0, 0 }, MD_EEPROM_SEGA, EE24_X24C01, true }, /* Wonder Boy in Monster World */
    { { "00001211", 0, 0 }, MD_EEPROM_SEGA, EE24_X24C01, false }, /* Sports Talk Baseball */
    { { "00004076", 0, 0 }, MD_EEPROM_SEGA, EE24_X24C01, false }, /* Dodge Danpei */
    { { "G-4524", 0, 0 }, MD_EEPROM_SEGA, EE24_X24C01, false }, /* Ninja Burai Densetsu */
    { { "00054503", 0, 0 }, MD_EEPROM_SEGA, EE24_X24C01, false }, /* Game Toshokan */
    { { "T-81033", 0, 0 }, MD_EEPROM_ACCLAIM16, EE24_X24C02, false }, /* NBA Jam (Japan) */
    { { "T-081326", 0, 0 }, MD_EEPROM_ACCLAIM16, EE24_X24C02, false }, /* NBA Jam */
    { { "T-081276", 0, 0 }, MD_EEPROM_ACCLAIM32, EE24_24C02, false }, /* NFL Quarterback Club */
    { { "T-81406", 0, 0 }, MD_EEPROM_ACCLAIM32, EE24_24C04, false }, /* NBA Jam TE */
    { { "T-081586", 0, 0 }, MD_EEPROM_ACCLAIM32, EE24_24C16, false }, /* NFL Quarterback Club '96 */
    { { "T-81476", 0, 0 }, MD_EEPROM_ACCLAIM32, EE24_24C65, false }, /* Frank Thomas Big Hurt */
    { { "T-81576", 0, 0 }, MD_EEPROM_ACCLAIM32, EE24_24C65, false }, /* College Slam */
    { { "T-120106", 0, 0 }, MD_EEPROM_CODEMASTERS, EE24_24C08, false }, /* Brian Lara Cricket */
    { { "T-120096", 0, 0 }, MD_EEPROM_CODEMASTERS, EE24_24C16, false }, /* Micro Machines 2 */
    { { "T-120146", 0, 0 }, MD_EEPROM_CODEMASTERS, EE24_24C65, false }, /* Brian Lara Cricket '96 */
    /* Micro Machines Military, '96 */
    { { "00000000", 0x168Bu, 0x444E4C44u }, MD_EEPROM_CODEMASTERS, EE24_24C08, false },
    { { "00000000", 0x165Eu, 0x444E4C44u }, MD_EEPROM_CODEMASTERS, EE24_24C16, false },
};

/* The J-Cart's games. */
static const KnownGame JCARTS[] = {
    { "T-120096", 0, 0 },                     /* Micro Machines 2 */
    { "00000000", 0x168Bu, 0x444E4C44u },     /* Micro Machines Military */
    { "00000000", 0x165Eu, 0x444E4C44u },     /* Micro Machines '96 */
    { "00000000", 0x168Bu, 0xFFFFFFFCu },     /* Super Skidmarks */
    { "00000000", 0x165Eu, 0xFFFFFFFCu },     /* Pete Sampras Tennis (prototype) */
    { "T-120066", 0, 0 },                     /* Pete Sampras Tennis */
    { "T-123456", 0, 0 },                     /* Pete Sampras Tennis '96 */
    { "XXXXXXXX", 0xDF39u, 0 },               /* its prototype */
};

/* The SRAM of games whose header has none, or a wrong one: on the odd bytes. */
typedef struct KnownSram {
    const char *serial;
    uint32_t    start, end;
} KnownSram;

static const KnownSram SRAMS[] = {
    { "T-50086", 0x200001u, 0x203FFFu }, /* PGA Tour Golf */
    { "ACLD007", 0x200001u, 0x200FFFu }, /* Winter Challenge */
    { "T-50286", 0x200001u, 0x203FFFu }, /* Buck Rogers: Countdown to Doomsday */
    { "T-26013", 0x200001u, 0x203FFFu }, /* Psy-O-Blade (its header's wrong) */
};

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static bool has_sega(const uint8_t *rom, size_t size)
{
    return size > HEADER + 4u && (memcmp(rom + HEADER, "SEGA", 4) == 0
                                  || memcmp(rom + HEADER + 1u, "SEGA", 4) == 0);
}

/* A Super Magic Drive's 16 KB block: its first half the odd bytes, its second the even. */
static void deinterleave(uint8_t *out, const uint8_t *in, size_t size)
{
    size_t block, i;
    for (block = 0; block < size; block += SMD_BLOCK) {
        for (i = 0; i < SMD_BLOCK / 2u; i++) {
            out[block + 2u * i] = in[block + SMD_BLOCK / 2u + i];
            out[block + 2u * i + 1u] = in[block + i];
        }
    }
}

/* A header's name, its trailing spaces cut (and runs of them made one). */
static void copy_title(char *out, const uint8_t *in)
{
    size_t i, n = 0;
    for (i = 0; i < MD_CART_TITLE_SIZE; i++) {
        char ch = in[i] >= 0x20 && in[i] < 0x7F ? (char)in[i] : ' ';
        if (ch != ' ' || (n > 0 && out[n - 1u] != ' ')) {
            out[n++] = ch;
        }
    }
    while (n > 0 && out[n - 1u] == ' ') {
        n--;
    }
    out[n] = '\0';
}

/* The region field: a new-style hex digit (its bits MD_REGION_*) or the old letters. */
static unsigned regions_of(const uint8_t *field)
{
    static const struct { char letter; unsigned region; } LETTERS[] = {
        { 'J', MD_REGION_JAPAN }, { 'U', MD_REGION_AMERICAS }, { 'E', MD_REGION_EUROPE },
    };
    unsigned regions = 0, i, j;
    char c = (char)field[0];
    if (field[1] == ' ' || field[1] == '\0') {
        if (c >= '0' && c <= '9') {
            return (unsigned)(c - '0') & 0x0Du;
        }
        if (c >= 'A' && c <= 'F') {
            return (unsigned)(c - 'A' + 10) & 0x0Du;
        }
    }
    for (i = 0; i < 3; i++) {
        for (j = 0; j < CORE_ARRAY_COUNT(LETTERS); j++) {
            if ((char)field[i] == LETTERS[j].letter) {
                regions |= LETTERS[j].region;
            }
        }
    }
    return regions;
}

const MdEepromWiring *md_cart_eeprom_wiring(MdEepromBoard board)
{
    return &WIRINGS[board];
}

/* Whether the header's serial holds `part`. */
static bool serial_has(const uint8_t *rom, const char *part)
{
    size_t n = strlen(part), i;
    for (i = 0; i + n <= H_SERIAL_SIZE; i++) {
        if (memcmp(rom + H_SERIAL + i, part, n) == 0) {
            return true;
        }
    }
    return false;
}

/* Whether the ROM is game `g`'s. */
static bool is_game(const MdCart *cart, const uint8_t *rom, const KnownGame *g)
{
    return serial_has(rom, g->serial) && (g->checksum == 0 || g->checksum == cart->checksum)
        && (g->stack == 0 || g->stack == be32(rom + H_STACK));
}

/* The save's bytes, erased (FFh). */
static void make_save(MdCart *cart, uint32_t size, bool battery)
{
    cart->sram_size = size;
    cart->battery = battery;
    cart->sram = (uint8_t *)core_alloc(size);
    memset(cart->sram, 0xFF, size);
}

/* SRAM from `start` to `end` (24 bits), on the bus `bus` (MD_SRAM_NONE: by the start's
 * byte). */
static CoreStatus set_sram(MdCart *cart, uint32_t start, uint32_t end, MdSramBus bus,
                           bool battery, CoreError *error)
{
    uint32_t bytes;
    cart->sram_bus = bus != MD_SRAM_NONE ? bus : start & 1u ? MD_SRAM_ODD : MD_SRAM_EVEN;
    cart->sram_start = start & ~1u;
    cart->sram_end = end | 1u;
    bytes = cart->sram_end - cart->sram_start + 1u;
    bytes = cart->sram_bus == MD_SRAM_WORD ? bytes : bytes / 2u;
    if (bytes > SRAM_MAX) {
        cart->sram_bus = MD_SRAM_NONE;
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "the header's SRAM (%lu bytes) is larger than a board's",
                              (unsigned long)bytes);
    }
    cart->sram_always = cart->sram_start >= cart->rom_size;
    make_save(cart, bytes, battery);
    return CORE_STATUS_OK;
}

/* A serial EEPROM: the chip on its board, its bytes kept. */
static void set_eeprom(MdCart *cart, MdEepromBoard board, Ee24Type type)
{
    cart->eeprom = board;
    cart->eeprom_type = type;
    make_save(cart, ee24_size(type), true);
}

/* The header's SRAM ("RA"), if it is sound, or its EEPROM. */
static CoreStatus header_save(MdCart *cart, const uint8_t *rom, CoreError *error)
{
    const uint8_t *h = rom + H_SRAM;
    uint32_t start, end;
    static const MdSramBus BUS[4] = { MD_SRAM_WORD, MD_SRAM_NONE, MD_SRAM_EVEN, MD_SRAM_ODD };
    start = be32(h + 4) & 0xFFFFFFu;
    end = be32(h + 8) & 0xFFFFFFu;
    if (h[2] == SRAM_EEPROM) {
        set_eeprom(cart, MD_EEPROM_SEGA, EE24_X24C01);
        return CORE_STATUS_OK;
    }
    if (end < start || start >= MD_CART_SPACE || end >= MD_CART_SPACE) {
        return CORE_STATUS_OK;                     /* nonsense: as no SRAM */
    }
    return set_sram(cart, start, end, BUS[(h[2] & SRAM_BUS) >> 3],
                    (h[2] & SRAM_BATTERY) != 0, error);
}

/* The save: a known board's (EEPROMS, SRAMS), else the header's. */
static CoreStatus find_save(MdCart *cart, const uint8_t *rom, CoreError *error)
{
    bool header = rom[H_SRAM] == 'R' && rom[H_SRAM + 1u] == 'A';
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(EEPROMS); i++) {
        const KnownEeprom *k = &EEPROMS[i];
        if (is_game(cart, rom, &k->game) && !(k->not_with_sram && header)) {
            set_eeprom(cart, k->board, k->type);
            return CORE_STATUS_OK;
        }
    }
    for (i = 0; i < CORE_ARRAY_COUNT(SRAMS); i++) {
        if (serial_has(rom, SRAMS[i].serial)) {
            return set_sram(cart, SRAMS[i].start, SRAMS[i].end, MD_SRAM_ODD, true, error);
        }
    }
    return header ? header_save(cart, rom, error) : CORE_STATUS_OK;
}

static void check_sum(MdCart *cart, const uint8_t *rom, size_t size)
{
    uint16_t sum = 0;
    size_t i;
    if (size < H_END) {
        return;
    }
    cart->checksum = (uint16_t)(rom[H_CHECKSUM] << 8 | rom[H_CHECKSUM + 1u]);
    for (i = H_END; i + 1u < size; i += 2u) {
        sum = (uint16_t)(sum + (rom[i] << 8 | rom[i + 1u]));
    }
    cart->checksum_ok = sum == cart->checksum;
}

CoreStatus md_cart_load(MdCart *cart, const uint8_t *data, size_t size, CoreError *error)
{
    bool smd = false;
    size_t i;
    CoreStatus status;
    memset(cart, 0, sizeof *cart);
    if (size % SMD_BLOCK == MD_COPIER_HEADER && size > MD_COPIER_HEADER) {
        data += MD_COPIER_HEADER;                  /* a copier's header */
        size -= MD_COPIER_HEADER;
        smd = !has_sega(data, size);
    }
    if (size < H_END) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "not a Mega Drive ROM: %lu bytes", (unsigned long)size);
    }
    if (size > MD_CART_MAX) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "the ROM is larger than 32 MB");
    }
    cart->rom_size = (uint32_t)((size + PAGE - 1u) & ~(size_t)(PAGE - 1u));
    cart->rom = (uint8_t *)core_alloc_zero(cart->rom_size);
    if (smd) {
        deinterleave(cart->rom, data, size);
    } else {
        memcpy(cart->rom, data, size);
    }
    copy_title(cart->title, cart->rom + H_TITLE);
    if (cart->title[0] == '\0') {
        copy_title(cart->title, cart->rom + H_TITLE_JAPAN);
    }
    cart->regions = regions_of(cart->rom + H_REGION);
    cart->mapper = size > MD_CART_SPACE;
    check_sum(cart, cart->rom, size);
    for (i = 0; i < CORE_ARRAY_COUNT(JCARTS); i++) {
        cart->jcart = cart->jcart || is_game(cart, cart->rom, &JCARTS[i]);
    }
    status = find_save(cart, cart->rom, error);
    if (status != CORE_STATUS_OK) {
        md_cart_free(cart);
    }
    return status;
}

void md_cart_free(MdCart *cart)
{
    core_free(cart->rom);
    core_free(cart->sram);
    memset(cart, 0, sizeof *cart);
}

long md_cart_sram_offset(const MdCart *cart, uint32_t address)
{
    uint32_t at = address - cart->sram_start;
    switch (cart->sram_bus) {
    case MD_SRAM_ODD: return address & 1u ? (long)(at >> 1) : -1;
    case MD_SRAM_EVEN: return address & 1u ? -1 : (long)(at >> 1);
    case MD_SRAM_WORD: return (long)at;
    default: return -1;
    }
}
