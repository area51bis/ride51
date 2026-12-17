/*
 * emu/atari/atari_cart.c - Cartridges (see atari_cart.h).
 */
#include "emu/atari/atari_cart.h"

#include "core/alloc.h"

#include <string.h>

#define CAR_HEADER 16u
#define KB         1024u
#define OSS_FILL   0xF0u        /* an OSS's area map: A000h-AFFFh FFh */
#define OSS_OFF    0xFFu        /* ... the cartridge off */

/* ---- Layouts: what 8000h-BFFFh show ---------------------------------------------------- */

static void all_off(int32_t pages[ATARI_CART_PAGES])
{
    unsigned i;
    for (i = 0; i < ATARI_CART_PAGES; i++) {
        pages[i] = ATARI_CART_OFF;
    }
}

/* 8 KB from `offset` in window `w` (0: 8000h, 1: A000h). */
static void put_8k(int32_t pages[ATARI_CART_PAGES], unsigned w, uint32_t offset)
{
    unsigned i;
    for (i = 0; i < 4u; i++) {
        pages[w * 4u + i] = (int32_t)(offset + i * 2u * KB);
    }
}

/* 4 KB from `offset` at 8000h + `q` x 4 KB; or FFh. */
static void put_4k(int32_t pages[ATARI_CART_PAGES], unsigned q, int32_t offset)
{
    pages[q * 2u] = offset;
    pages[q * 2u + 1u] = offset < 0 ? offset : offset + (int32_t)(2u * KB);
}

/* A kind that does not bank (its pages as they are), until it switches itself off. */
static void lay_fixed(const AtariCart *c, int32_t pages[ATARI_CART_PAGES])
{
    unsigned i;
    for (i = 0; i < ATARI_CART_PAGES; i++) {
        pages[i] = c->off ? ATARI_CART_OFF : c->type->fixed[i];
    }
}

/* A bank of 8 KB at A000h. */
static void lay_a0(const AtariCart *c, int32_t pages[ATARI_CART_PAGES])
{
    all_off(pages);
    if (!c->off) {
        put_8k(pages, 1, (c->bank & c->type->mask) * 8u * KB);
    }
}

/* A bank of 8 KB at 8000h, the last at A000h (XEGS, DB). */
static void lay_xegs(const AtariCart *c, int32_t pages[ATARI_CART_PAGES])
{
    all_off(pages);
    if (!c->off) {
        put_8k(pages, 0, (c->bank & c->type->mask) * 8u * KB);
        put_8k(pages, 1, (uint32_t)c->size - 8u * KB);
    }
}

/* XEGS's banks 8-15: 8000h a bank while bit 3 is set, else FFh; A000h the last. */
static void lay_xegs_8f(const AtariCart *c, int32_t pages[ATARI_CART_PAGES])
{
    if (c->bank & 8u) {
        put_8k(pages, 0, (c->bank & 7u) * 8u * KB);
    } else {
        put_4k(pages, 0, ATARI_CART_FILL);
        put_4k(pages, 1, ATARI_CART_FILL);
    }
    put_8k(pages, 1, (uint32_t)c->size - 8u * KB);
}

/* A bank of 16 KB at 8000h-BFFFh (MegaCart). */
static void lay_16k(const AtariCart *c, int32_t pages[ATARI_CART_PAGES])
{
    uint32_t offset = (c->bank & c->type->mask) * 16u * KB;
    all_off(pages);
    if (!c->off) {
        put_8k(pages, 0, offset);
        put_8k(pages, 1, offset + 8u * KB);
    }
}

/* OSS: a bank of 4 KB at A000h (or FFh), B000h fixed. */
static void lay_oss(const AtariCart *c, int32_t pages[ATARI_CART_PAGES])
{
    all_off(pages);
    if (!c->off) {
        put_4k(pages, 2, c->bank == OSS_FILL ? ATARI_CART_FILL : (int32_t)(c->bank * 4u * KB));
        put_4k(pages, 3, (int32_t)c->type->base);
    }
}

/* Bounty Bob: 8000h-8FFFh one of the first four 4 KB banks (bank bits 0-1), 9000h-9FFFh one
 * of the next four (bits 2-3), A000h-BFFFh the last 8 KB. */
static void lay_bounty_bob(const AtariCart *c, int32_t pages[ATARI_CART_PAGES])
{
    put_4k(pages, 0, (int32_t)((c->bank & 3u) * 4u * KB));
    put_4k(pages, 1, (int32_t)(16u * KB + (c->bank >> 2 & 3u) * 4u * KB));
    put_8k(pages, 1, 32u * KB);
}

/* SIC!: a bank of 16 KB, its lower half at 8000h while bit 5 is set, its upper at A000h
 * unless bit 6 is. */
static void lay_sic(const AtariCart *c, int32_t pages[ATARI_CART_PAGES])
{
    uint32_t offset = (c->bank & c->type->mask) * 16u * KB;
    all_off(pages);
    if (c->bank & 0x20u) {
        put_8k(pages, 0, offset);
    }
    if (!(c->bank & 0x40u)) {
        put_8k(pages, 1, offset + 8u * KB);
    }
}

/* ---- Selects: what an access of the control area does ---------------------------------- */

static void sel_off(AtariCart *c, uint8_t address, uint8_t value)
{
    CORE_UNUSED(address);
    CORE_UNUSED(value);
    c->off = true;
}

static void sel_by(AtariCart *c, uint8_t by)
{
    c->bank = by & c->type->mask;
    c->off = (by & c->type->off_bit) != 0;
}

/* The bank by the address's bits (Williams, Atarimax, Turbosoft, DB, MegaMax). */
static void sel_address(AtariCart *c, uint8_t address, uint8_t value)
{
    CORE_UNUSED(value);
    sel_by(c, address);
}

/* The bank by the byte written (XEGS, MegaCart, Atrax). */
static void sel_value(AtariCart *c, uint8_t address, uint8_t value)
{
    CORE_UNUSED(address);
    sel_by(c, value);
}

/* The bank by the address's bits inverted (Express, Diamond, SpartaDOS X: bits 0-2, then
 * bit 4 as bank bit 3). */
static void sel_inverted(AtariCart *c, uint8_t address, uint8_t value)
{
    unsigned inverted = (unsigned)~address;
    CORE_UNUSED(value);
    c->bank = ((inverted & 7u) | ((inverted >> 1) & 8u)) & c->type->mask;
    c->off = (address & c->type->off_bit) != 0;
}

/* Each access the next bank, round (Ultracart: then off a turn; aDawliah). */
static void sel_cycle(AtariCart *c, uint8_t address, uint8_t value)
{
    uint32_t last = c->type->mask + (c->type->off_bit != 0 ? 1u : 0u);
    CORE_UNUSED(address);
    CORE_UNUSED(value);
    c->bank = c->bank >= last ? 0u : c->bank + 1u;
    c->off = c->bank > c->type->mask;
}

/* Each access the next bank, then off for good (Blizzard 32K). */
static void sel_climb(AtariCart *c, uint8_t address, uint8_t value)
{
    CORE_UNUSED(address);
    CORE_UNUSED(value);
    if (c->bank <= c->type->mask) {
        c->bank++;
    }
    c->off = c->bank > c->type->mask;
}

static void sel_oss(AtariCart *c, uint8_t address, uint8_t value)
{
    uint8_t to = c->type->map[address & 0x0Fu];
    CORE_UNUSED(value);
    c->off = to == OSS_OFF;
    if (!c->off) {
        c->bank = to;
    }
}

static void sel_sic(AtariCart *c, uint8_t address, uint8_t value)
{
    CORE_UNUSED(address);
    c->bank = value;
}

/* The Flash MegaCart 4 MB: the byte the bank, FFh off. */
static void sel_flash(AtariCart *c, uint8_t address, uint8_t value)
{
    CORE_UNUSED(address);
    c->bank = value;
    c->off = value == 0xFFu;
}

/* ---- Touches: an access of its own windows -------------------------------------------- */

/* Bounty Bob: an access of 8FF6h-8FF9h chooses 8000h-8FFFh's bank, of 9FF6h-9FF9h
 * 9000h-9FFFh's. */
static void touch_bounty_bob(AtariCart *c, uint16_t address)
{
    unsigned low = address & 0x0FFFu, shift = (address & 0x1000u) ? 2u : 0u;
    if (low >= 0xFF6u && low <= 0xFF9u) {
        c->bank = (c->bank & ~(3u << shift)) | (low - 0xFF6u) << shift;
    }
}

/* ---- Wirings: Atrax's EPROMs (as atari800 has them) ------------------------------------ */

static const AtariCartWiring ATRAX_GAMES = {
    { 5, 6, 7, 12, 0, 1, 2, 3, 4, 8, 10, 11, 9, 13, 14, 15, 16 },
    { 4, 5, 2, 7, 3, 0, 1, 6 },
};
static const AtariCartWiring ATRAX_SDX = {
    { 6, 7, 12, 15, 14, 13, 8, 5, 4, 3, 0, 1, 2, 9, 11, 10, 16 },
    { 1, 3, 7, 6, 0, 2, 5, 4 },
};

/* Port address `i`'s EPROM address. */
static uint32_t wired_address(const AtariCartWiring *w, uint32_t i)
{
    uint32_t out = 0;
    unsigned line;
    for (line = 0; line < 17u; line++) {
        out |= (i >> line & 1u) << w->address[line];
    }
    return out;
}

/* The ROM as the computer reads it (`read`: from the EPROM's bytes) or back. */
static void cross(const AtariCartWiring *w, const uint8_t *from, uint8_t *to, size_t size,
                  bool read)
{
    uint8_t lines[256];
    unsigned v, line;
    uint32_t i;
    for (v = 0; v < 256u; v++) {                     /* the EPROM's byte -> the port's */
        unsigned d = 0;
        for (line = 0; line < 8u; line++) {
            d |= (v >> line & 1u) << w->data[line];
        }
        lines[read ? v : d] = (uint8_t)(read ? d : v);
    }
    for (i = 0; i < size; i++) {
        uint32_t at = wired_address(w, i);
        if (read) {
            to[i] = lines[from[at]];
        } else {
            to[at] = lines[from[i]];
        }
    }
}

/* ---- The kinds ------------------------------------------------------------------------- */

#define F ATARI_CART_FILL
#define O ATARI_CART_OFF
static const int32_t STD_8[]   = { O, O, O, O, 0x0000, 0x0800, 0x1000, 0x1800 };
static const int32_t STD_16[]  = { 0x0000, 0x0800, 0x1000, 0x1800,
                                   0x2000, 0x2800, 0x3000, 0x3800 };
static const int32_t STD_2[]   = { O, O, O, O, F, F, F, 0x0000 };
static const int32_t STD_4[]   = { O, O, O, O, F, F, 0x0000, 0x0800 };
static const int32_t RIGHT_8[] = { 0x0000, 0x0800, 0x1000, 0x1800, O, O, O, O };
static const int32_t RIGHT_4[] = { F, F, 0x0000, 0x0800, O, O, O, O };
static const int32_t MIRROR_4[] = { O, O, O, O, 0x0000, 0x0800, 0x0000, 0x0800 };
#undef F
#undef O

/* OSS: the control area's low 4 bits to A000h's bank. */
#define X OSS_FILL
#define D OSS_OFF
static const uint8_t OSS_034M[16] = { 0, X, X, 1, 2, X, X, 1, D, D, D, D, D, D, D, D };
static const uint8_t OSS_043M[16] = { 0, X, X, 2, 1, X, X, 2, D, D, D, D, D, D, D, D };
static const uint8_t OSS_M091[16] = { 1, 3, 1, 3, 1, 3, 1, 3, D, 2, D, 2, D, 2, D, 2 };
static const uint8_t OSS_8K[16]   = { 1, 1, 1, 1, 1, 1, 1, 1, D, 0, D, 0, D, 0, D, 0 };
#undef X
#undef D

#define KIND(i, n, k) .id = (i), .name = (n), .kb = (k)
#define FIXED(p)      .layout = lay_fixed, .fixed = (p)
#define ANY           .low = 0x00, .high = 0xFF
#define READS         .on_read = true

const AtariCartType ATARI_CART_TYPES[] = {
    { KIND(1, "Standard 8K", 8), FIXED(STD_8) },
    { KIND(2, "Standard 16K", 16), FIXED(STD_16) },
    { KIND(3, "OSS two chip 16K (034M)", 16), READS, ANY, .select = sel_oss,
      .layout = lay_oss, .map = OSS_034M, .base = 0x3000, .reset = 1 },
    { KIND(5, "DB 32K", 32), READS, ANY, .select = sel_address, .layout = lay_xegs,
      .mask = 3 },
    { KIND(8, "Williams 64K", 64), READS, ANY, .select = sel_address, .layout = lay_a0,
      .mask = 7, .off_bit = 8 },
    { KIND(9, "Express 64K", 64), READS, .low = 0x70, .high = 0x7F, .select = sel_inverted,
      .layout = lay_a0, .mask = 7, .off_bit = 8 },
    { KIND(10, "Diamond 64K", 64), READS, .low = 0xD0, .high = 0xDF, .select = sel_inverted,
      .layout = lay_a0, .mask = 7, .off_bit = 8 },
    { KIND(11, "SpartaDOS X 64K", 64), READS, .low = 0xE0, .high = 0xEF,
      .select = sel_inverted, .layout = lay_a0, .mask = 7, .off_bit = 8 },
    { KIND(12, "XEGS 32K", 32), ANY, .select = sel_value, .layout = lay_xegs, .mask = 3 },
    { KIND(13, "XEGS 64K (banks 0-7)", 64), ANY, .select = sel_value, .layout = lay_xegs,
      .mask = 7 },
    { KIND(14, "XEGS 128K", 128), ANY, .select = sel_value, .layout = lay_xegs,
      .mask = 0x0F },
    { KIND(15, "OSS one chip 16K (M091)", 16), READS, ANY, .select = sel_oss,
      .layout = lay_oss, .map = OSS_M091 },
    { KIND(17, "Atrax 128K (decoded)", 128), ANY, .select = sel_value, .layout = lay_a0,
      .mask = 0x0F, .off_bit = 0x80 },
    { KIND(18, "Bounty Bob 40K", 40), .layout = lay_bounty_bob, .hot = 0x0A,
      .touch = touch_bounty_bob },
    { KIND(21, "Right slot 8K", 8), .right = true, FIXED(RIGHT_8) },
    { KIND(22, "Williams 32K", 32), READS, ANY, .select = sel_address, .layout = lay_a0,
      .mask = 3, .off_bit = 8 },
    { KIND(23, "XEGS 256K", 256), ANY, .select = sel_value, .layout = lay_xegs,
      .mask = 0x1F },
    { KIND(24, "XEGS 512K", 512), ANY, .select = sel_value, .layout = lay_xegs,
      .mask = 0x3F },
    { KIND(25, "XEGS 1M", 1024), ANY, .select = sel_value, .layout = lay_xegs,
      .mask = 0x7F },
    { KIND(26, "MegaCart 16K", 16), ANY, .select = sel_value, .layout = lay_16k,
      .mask = 0, .off_bit = 0x80 },
    { KIND(27, "MegaCart 32K", 32), ANY, .select = sel_value, .layout = lay_16k,
      .mask = 1, .off_bit = 0x80 },
    { KIND(28, "MegaCart 64K", 64), ANY, .select = sel_value, .layout = lay_16k,
      .mask = 3, .off_bit = 0x80 },
    { KIND(29, "MegaCart 128K", 128), ANY, .select = sel_value, .layout = lay_16k,
      .mask = 7, .off_bit = 0x80 },
    { KIND(30, "MegaCart 256K", 256), ANY, .select = sel_value, .layout = lay_16k,
      .mask = 0x0F, .off_bit = 0x80 },
    { KIND(31, "MegaCart 512K", 512), ANY, .select = sel_value, .layout = lay_16k,
      .mask = 0x1F, .off_bit = 0x80 },
    { KIND(32, "MegaCart 1M", 1024), ANY, .select = sel_value, .layout = lay_16k,
      .mask = 0x3F, .off_bit = 0x80 },
    { KIND(33, "Switchable XEGS 32K", 32), ANY, .select = sel_value, .layout = lay_xegs,
      .mask = 3, .off_bit = 0x80 },
    { KIND(34, "Switchable XEGS 64K", 64), ANY, .select = sel_value, .layout = lay_xegs,
      .mask = 7, .off_bit = 0x80 },
    { KIND(35, "Switchable XEGS 128K", 128), ANY, .select = sel_value, .layout = lay_xegs,
      .mask = 0x0F, .off_bit = 0x80 },
    { KIND(36, "Switchable XEGS 256K", 256), ANY, .select = sel_value, .layout = lay_xegs,
      .mask = 0x1F, .off_bit = 0x80 },
    { KIND(37, "Switchable XEGS 512K", 512), ANY, .select = sel_value, .layout = lay_xegs,
      .mask = 0x3F, .off_bit = 0x80 },
    { KIND(38, "Switchable XEGS 1M", 1024), ANY, .select = sel_value, .layout = lay_xegs,
      .mask = 0x7F, .off_bit = 0x80 },
    { KIND(39, "Phoenix 8K", 8), READS, ANY, .select = sel_off, FIXED(STD_8) },
    { KIND(40, "Blizzard 16K", 16), READS, ANY, .select = sel_off, FIXED(STD_16) },
    { KIND(41, "Atarimax 128K", 128), READS, .low = 0x00, .high = 0x1F,
      .select = sel_address, .layout = lay_a0, .mask = 0x0F, .off_bit = 0x10 },
    { KIND(42, "Atarimax 1M (old)", 1024), READS, ANY, .select = sel_address,
      .layout = lay_a0, .mask = 0x7F, .off_bit = 0x80, .reset = 0x7F },
    { KIND(43, "SpartaDOS X 128K", 128), READS, .low = 0xE0, .high = 0xFF,
      .select = sel_inverted, .layout = lay_a0, .mask = 0x0F, .off_bit = 8 },
    { KIND(44, "OSS 8K", 8), READS, ANY, .select = sel_oss, .layout = lay_oss,
      .map = OSS_8K },
    { KIND(45, "OSS two chip 16K (043M)", 16), READS, ANY, .select = sel_oss,
      .layout = lay_oss, .map = OSS_043M, .base = 0x3000 },
    { KIND(46, "Blizzard 4K", 4), READS, ANY, .select = sel_off, FIXED(MIRROR_4) },
    { KIND(48, "Atrax SDX 64K", 64), READS, .low = 0xE0, .high = 0xEF,
      .select = sel_inverted, .layout = lay_a0, .mask = 7, .off_bit = 8,
      .wiring = &ATRAX_SDX },
    { KIND(49, "Atrax SDX 128K", 128), READS, .low = 0xE0, .high = 0xFF,
      .select = sel_inverted, .layout = lay_a0, .mask = 0x0F, .off_bit = 8,
      .wiring = &ATRAX_SDX },
    { KIND(50, "Turbosoft 64K", 64), READS, ANY, .select = sel_address, .layout = lay_a0,
      .mask = 7, .off_bit = 0x10 },
    { KIND(51, "Turbosoft 128K", 128), READS, ANY, .select = sel_address, .layout = lay_a0,
      .mask = 0x0F, .off_bit = 0x10 },
    { KIND(52, "Ultracart 32K", 32), READS, ANY, .select = sel_cycle, .layout = lay_a0,
      .mask = 3, .off_bit = 1 },
    { KIND(53, "Low bank 8K", 8), FIXED(RIGHT_8) },
    { KIND(54, "SIC! 128K", 128), .readable = true, .low = 0x00, .high = 0x1F,
      .select = sel_sic, .layout = lay_sic, .mask = 7 },
    { KIND(55, "SIC! 256K", 256), .readable = true, .low = 0x00, .high = 0x1F,
      .select = sel_sic, .layout = lay_sic, .mask = 0x0F },
    { KIND(56, "SIC! 512K", 512), .readable = true, .low = 0x00, .high = 0x1F,
      .select = sel_sic, .layout = lay_sic, .mask = 0x1F },
    { KIND(57, "Standard 2K", 2), FIXED(STD_2) },
    { KIND(58, "Standard 4K", 4), FIXED(STD_4) },
    { KIND(59, "Right slot 4K", 4), .right = true, FIXED(RIGHT_4) },
    { KIND(60, "Blizzard 32K", 32), READS, ANY, .select = sel_climb, .layout = lay_a0,
      .mask = 3 },
    { KIND(61, "MegaMax 2M", 2048), READS, ANY, .select = sel_address, .layout = lay_16k,
      .mask = 0x7F, .off_bit = 0x80 },
    { KIND(63, "Flash MegaCart 4M", 4096), .readable = true, ANY, .select = sel_flash,
      .layout = lay_16k, .mask = 0xFF, .reset = 254 },
    { KIND(64, "MegaCart 2M", 2048), ANY, .select = sel_value, .layout = lay_16k,
      .mask = 0x7F, .off_bit = 0x80 },
    { KIND(67, "XEGS 64K (banks 8-15)", 64), ANY, .select = sel_value,
      .layout = lay_xegs_8f, .mask = 0x0F },
    { KIND(68, "Atrax 128K", 128), ANY, .select = sel_value, .layout = lay_a0,
      .mask = 0x0F, .off_bit = 0x80, .wiring = &ATRAX_GAMES },
    { KIND(69, "aDawliah 32K", 32), READS, ANY, .select = sel_cycle, .layout = lay_a0,
      .mask = 3 },
    { KIND(70, "aDawliah 64K", 64), READS, ANY, .select = sel_cycle, .layout = lay_a0,
      .mask = 7 },
    { KIND(75, "Atarimax 1M", 1024), READS, ANY, .select = sel_address, .layout = lay_a0,
      .mask = 0x7F, .off_bit = 0x80 },
};
const size_t ATARI_CART_TYPE_COUNT = CORE_ARRAY_COUNT(ATARI_CART_TYPES);

/* A raw ROM's kind by its size. */
static const struct {
    uint32_t size;
    uint8_t  id;
} RAW_KINDS[] = {
    { 2u * KB, 57 }, { 4u * KB, 58 }, { 8u * KB, 1 }, { 16u * KB, 2 },
};

static const AtariCartType *type_of(uint32_t id)
{
    size_t i;
    for (i = 0; i < ATARI_CART_TYPE_COUNT; i++) {
        if (ATARI_CART_TYPES[i].id == id) {
            return &ATARI_CART_TYPES[i];
        }
    }
    return NULL;
}

static uint32_t big_endian(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

/* ---- The cartridge --------------------------------------------------------------------- */

bool atari_cart_open(AtariCart *c, const uint8_t *data, size_t size, CoreError *err)
{
    const AtariCartType *type = NULL;
    size_t i;
    if (size >= CAR_HEADER && memcmp(data, "CART", 4) == 0) {
        uint32_t id = big_endian(data + 4);
        type = type_of(id);
        if (type == NULL) {
            core_error_set(err, CORE_STATUS_UNSUPPORTED, "a cartridge of type %u: not emulated",
                           (unsigned)id);
            return false;
        }
        if (size - CAR_HEADER < (size_t)type->kb * KB) {
            core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                           "a cartridge (%s) cut short: %u bytes of %u", type->name,
                           (unsigned)(size - CAR_HEADER), (unsigned)type->kb * KB);
            return false;
        }
        data += CAR_HEADER;
    } else {
        for (i = 0; i < CORE_ARRAY_COUNT(RAW_KINDS) && type == NULL; i++) {
            type = RAW_KINDS[i].size == size ? type_of(RAW_KINDS[i].id) : NULL;
        }
        if (type == NULL) {
            core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                           "a cartridge's ROM of %u bytes: its kind unknown (a CAR file "
                           "says it)", (unsigned)size);
            return false;
        }
    }
    memset(c, 0, sizeof *c);
    c->type = type;
    c->size = (size_t)type->kb * KB;
    c->rom = (uint8_t *)core_alloc(c->size);
    if (type->wiring != NULL) {
        cross(type->wiring, data, c->rom, c->size, true);
    } else {
        memcpy(c->rom, data, c->size);
    }
    atari_cart_reset(c);
    return true;
}

void atari_cart_close(AtariCart *c)
{
    core_free(c->rom);
    memset(c, 0, sizeof *c);
}

void atari_cart_reset(AtariCart *c)
{
    if (c->type != NULL) {
        c->bank = c->type->reset;
        c->off = false;
    }
}

bool atari_cart_access(AtariCart *c, uint8_t address, uint8_t value, bool write)
{
    uint32_t bank;
    bool off;
    if (c->type == NULL || c->type->select == NULL || (!write && !c->type->on_read)
        || address < c->type->low || address > c->type->high) {
        return false;
    }
    bank = c->bank;
    off = c->off;
    c->type->select(c, address, value);
    return bank != c->bank || off != c->off;
}

uint8_t atari_cart_hot(const AtariCart *c)
{
    return c->type != NULL ? c->type->hot : 0u;
}

bool atari_cart_touch(AtariCart *c, uint16_t address)
{
    uint32_t bank = c->bank;
    c->type->touch(c, address);
    return bank != c->bank;
}

uint8_t atari_cart_read(const AtariCart *c, uint8_t address, uint8_t bus)
{
    return c->type != NULL && c->type->readable && address < 0x20u ? (uint8_t)c->bank : bus;
}

void atari_cart_pages(const AtariCart *c, int32_t pages[ATARI_CART_PAGES])
{
    unsigned i;
    if (c->type == NULL) {
        all_off(pages);
        return;
    }
    c->type->layout(c, pages);
    for (i = 0; i < ATARI_CART_PAGES; i++) {          /* a bank past the ROM wraps */
        if (pages[i] >= 0) {
            pages[i] = (int32_t)((uint32_t)pages[i] % c->size);
        }
    }
}

void atari_cart_image(const AtariCart *c, uint8_t **out, size_t *size)
{
    uint32_t sum = 0;
    size_t i;
    uint8_t *car = (uint8_t *)core_alloc(CAR_HEADER + c->size);
    if (c->type->wiring != NULL) {
        cross(c->type->wiring, c->rom, car + CAR_HEADER, c->size, false);
    } else {
        memcpy(car + CAR_HEADER, c->rom, c->size);
    }
    for (i = 0; i < c->size; i++) {
        sum += car[CAR_HEADER + i];
    }
    memcpy(car, "CART", 4);
    for (i = 0; i < 4u; i++) {
        car[4 + i] = (uint8_t)((uint32_t)c->type->id >> (24u - 8u * i));
        car[8 + i] = (uint8_t)(sum >> (24u - 8u * i));
        car[12 + i] = 0;
    }
    *out = car;
    *size = CAR_HEADER + c->size;
}
