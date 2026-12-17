/*
 * emu/snes/snes_cart.c - Cartridges (see snes_cart.h).
 */
#include "emu/snes/snes_cart.h"

#include "core/alloc.h"
#include "emu/snes/snes_cx4.h"
#include "emu/snes/snes_necdsp.h"
#include "emu/snes/snes_spc7110.h"
#include "emu/snes/snes_st018.h"

#include <string.h>

#define PAGE           0x1000u
#define LOROM_HEADER   0x007FC0u
#define HIROM_HEADER   0x00FFC0u
#define EXHIROM_HEADER 0x40FFC0u
#define MAX_SRAM_LOG   8u          /* 256 KB: the largest a board has */

/* The header's fields, from its base. */
#define H_MAP        0x15u
#define H_CHIPSET    0x16u
#define H_ROM_SIZE   0x17u
#define H_SRAM_SIZE  0x18u
#define H_REGION     0x19u
#define H_DEVELOPER  0x1Au
#define H_COMPLEMENT 0x1Cu
#define H_CHECKSUM   0x1Eu
#define H_RESET      0x3Cu
#define H_SUBTYPE    (-1)          /* the expanded header's chipset subtype, before the title */
#define H_EXPANSION_RAM (-3)       /* the expanded header's RAM size (log2 of KB) */

/* A window of the map: banks `bank_lo`-`bank_hi`, addresses `addr_lo`-`addr_hi`;
 * offset = base + ((bank & bank_and) << bank_shift) + (address & addr_and). */
typedef struct MapRow {
    uint8_t      bank_lo, bank_hi;
    uint16_t     addr_lo, addr_hi;
    SnesCartArea area;
    uint32_t     base;
    uint8_t      bank_and, bank_shift;
    uint16_t     addr_and;
} MapRow;

#define ROWS_END { 0, 0, 0, 0, SNES_CART_NONE, 0, 0, 0, 0 }   /* addr_hi 0: the end */
#define ROWS_ONLY { 0x00, 0xFF, 0x0000, 0xFFFF, SNES_CART_NONE, 0, 0, 0, 0 }   /* no map after */

/* LoROM: 32 KB of ROM a bank at 8000h; SRAM at 70h-7Dh, F0h-FFh 0000h-7FFFh; the ROM
 * mirrored below 8000h in banks 40h-7Dh and C0h-FFh. */
static const MapRow LOROM[] = {
    { 0x00, 0x7D, 0x8000, 0xFFFF, SNES_CART_ROM,  0, 0x7F, 15, 0x7FFF },
    { 0x80, 0xFF, 0x8000, 0xFFFF, SNES_CART_ROM,  0, 0x7F, 15, 0x7FFF },
    { 0x70, 0x7D, 0x0000, 0x7FFF, SNES_CART_SRAM, 0, 0x0F, 15, 0x7FFF },
    { 0xF0, 0xFF, 0x0000, 0x7FFF, SNES_CART_SRAM, 0, 0x0F, 15, 0x7FFF },
    { 0x40, 0x7D, 0x0000, 0x7FFF, SNES_CART_ROM,  0, 0x7F, 15, 0x7FFF },
    { 0xC0, 0xFF, 0x0000, 0x7FFF, SNES_CART_ROM,  0, 0x7F, 15, 0x7FFF },
    ROWS_END
};

/* HiROM: 64 KB banks at 40h-7Dh and C0h-FFh, their upper halves at 8000h of 00h-3Fh and
 * 80h-BFh; SRAM in 8 KB windows at 6000h of 20h-3Fh and A0h-BFh. */
static const MapRow HIROM[] = {
    { 0x20, 0x3F, 0x6000, 0x7FFF, SNES_CART_SRAM, 0, 0x1F, 13, 0x1FFF },
    { 0xA0, 0xBF, 0x6000, 0x7FFF, SNES_CART_SRAM, 0, 0x1F, 13, 0x1FFF },
    { 0x00, 0x3F, 0x8000, 0xFFFF, SNES_CART_ROM,  0, 0x3F, 16, 0xFFFF },
    { 0x80, 0xBF, 0x8000, 0xFFFF, SNES_CART_ROM,  0, 0x3F, 16, 0xFFFF },
    { 0x40, 0x7D, 0x0000, 0xFFFF, SNES_CART_ROM,  0, 0x3F, 16, 0xFFFF },
    { 0xC0, 0xFF, 0x0000, 0xFFFF, SNES_CART_ROM,  0, 0x3F, 16, 0xFFFF },
    ROWS_END
};

/* ExHiROM: HiROM's with the first 4 MB in banks 80h-FFh and the next in 00h-7Dh. */
static const MapRow EXHIROM[] = {
    { 0x20, 0x3F, 0x6000, 0x7FFF, SNES_CART_SRAM, 0, 0x1F, 13, 0x1FFF },
    { 0xA0, 0xBF, 0x6000, 0x7FFF, SNES_CART_SRAM, 0, 0x1F, 13, 0x1FFF },
    { 0x80, 0xBF, 0x8000, 0xFFFF, SNES_CART_ROM,  0, 0x3F, 16, 0xFFFF },
    { 0xC0, 0xFF, 0x0000, 0xFFFF, SNES_CART_ROM,  0, 0x3F, 16, 0xFFFF },
    { 0x00, 0x3F, 0x8000, 0xFFFF, SNES_CART_ROM,  0x400000, 0x3F, 16, 0xFFFF },
    { 0x40, 0x7D, 0x0000, 0xFFFF, SNES_CART_ROM,  0x400000, 0x3F, 16, 0xFFFF },
    ROWS_END
};

/* The coprocessors' boards: their rows, before the map's (bsnes's boards). A DSP's ports
 * by one address line (the offset nonzero for SR). */
static const MapRow NEC_LOROM[] = {   /* DR 8000h-BFFFh, SR C000h-FFFFh */
    { 0x30, 0x3F, 0x8000, 0xFFFF, SNES_CART_CHIP, 0, 0, 0, 0x4000 },
    { 0xB0, 0xBF, 0x8000, 0xFFFF, SNES_CART_CHIP, 0, 0, 0, 0x4000 },
    ROWS_END
};

static const MapRow NEC_LOROM_RAM[] = {
    { 0x60, 0x6F, 0x0000, 0x7FFF, SNES_CART_CHIP, 0, 0, 0, 0x4000 },
    { 0xE0, 0xEF, 0x0000, 0x7FFF, SNES_CART_CHIP, 0, 0, 0, 0x4000 },
    ROWS_END
};

static const MapRow NEC_LOROM_RAM_SMALL[] = {   /* a ROM of 1 MB at most: SRAM 0000h-FFFFh */
    { 0x20, 0x3F, 0x8000, 0xFFFF, SNES_CART_CHIP, 0, 0, 0, 0x4000 },
    { 0xA0, 0xBF, 0x8000, 0xFFFF, SNES_CART_CHIP, 0, 0, 0, 0x4000 },
    { 0x70, 0x7D, 0x0000, 0xFFFF, SNES_CART_SRAM, 0, 0x0F, 16, 0xFFFF },
    { 0xF0, 0xFF, 0x0000, 0xFFFF, SNES_CART_SRAM, 0, 0x0F, 16, 0xFFFF },
    ROWS_END
};

static const MapRow NEC_HIROM[] = {   /* DR 6000h-6FFFh, SR 7000h-7FFFh */
    { 0x00, 0x1F, 0x6000, 0x7FFF, SNES_CART_CHIP, 0, 0, 0, 0x1000 },
    { 0x80, 0x9F, 0x6000, 0x7FFF, SNES_CART_CHIP, 0, 0, 0, 0x1000 },
    ROWS_END
};

static const MapRow EXNEC_LOROM[] = {   /* DR even, SR odd; the data RAM's 4 KB */
    { 0x60, 0x67, 0x0000, 0x3FFF, SNES_CART_CHIP, 0, 0, 0, 0x0001 },
    { 0xE0, 0xE7, 0x0000, 0x3FFF, SNES_CART_CHIP, 0, 0, 0, 0x0001 },
    { 0x68, 0x6F, 0x0000, 0x7FFF, SNES_CART_CHIP_RAM, 0, 0, 0, 0x0FFF },
    { 0xE8, 0xEF, 0x0000, 0x7FFF, SNES_CART_CHIP_RAM, 0, 0, 0, 0x0FFF },
    ROWS_END
};

/* The SA-1's: its registers, the I-RAM, the BW-RAM's window and the ROM through the chip
 * (the offset the address; the ROM's pages the MMC's); the BW-RAM linear in 40h-4Fh. */
#define SA1_ROW(lo, hi, from, to) { lo, hi, from, to, SNES_CART_CHIP, 0, 0xFF, 16, 0xFFFF }
static const MapRow SA1[] = {
    SA1_ROW(0x00, 0x3F, 0x2200, 0x23FF), SA1_ROW(0x80, 0xBF, 0x2200, 0x23FF),
    SA1_ROW(0x00, 0x3F, 0x3000, 0x37FF), SA1_ROW(0x80, 0xBF, 0x3000, 0x37FF),
    SA1_ROW(0x00, 0x3F, 0x6000, 0xFFFF), SA1_ROW(0x80, 0xBF, 0x6000, 0xFFFF),
    SA1_ROW(0xC0, 0xFF, 0x0000, 0xFFFF),
    { 0x40, 0x4F, 0x0000, 0xFFFF, SNES_CART_CHIP_RAM, 0, 0x0F, 16, 0xFFFF },
    ROWS_ONLY
};

/* The Super FX's: its registers at 3000h-34FFh, the ROM as LoROM's halves and whole in
 * 40h-5Fh, the RAM (the GSU's too) at 6000h-7FFFh (its first 8 KB) and in 70h-71h. */
static const MapRow GSU[] = {
    { 0x00, 0x3F, 0x3000, 0x34FF, SNES_CART_CHIP, 0, 0, 0, 0x03FF },
    { 0x80, 0xBF, 0x3000, 0x34FF, SNES_CART_CHIP, 0, 0, 0, 0x03FF },
    { 0x00, 0x3F, 0x6000, 0x7FFF, SNES_CART_CHIP_RAM, 0, 0, 0, 0x1FFF },
    { 0x80, 0xBF, 0x6000, 0x7FFF, SNES_CART_CHIP_RAM, 0, 0, 0, 0x1FFF },
    { 0x00, 0x3F, 0x8000, 0xFFFF, SNES_CART_ROM, 0, 0x3F, 15, 0x7FFF },
    { 0x80, 0xBF, 0x8000, 0xFFFF, SNES_CART_ROM, 0, 0x3F, 15, 0x7FFF },
    { 0x40, 0x5F, 0x0000, 0xFFFF, SNES_CART_ROM, 0, 0x1F, 16, 0xFFFF },
    { 0xC0, 0xDF, 0x0000, 0xFFFF, SNES_CART_ROM, 0, 0x1F, 16, 0xFFFF },
    { 0x70, 0x71, 0x0000, 0xFFFF, SNES_CART_CHIP_RAM, 0, 0x01, 16, 0xFFFF },
    { 0xF0, 0xF1, 0x0000, 0xFFFF, SNES_CART_CHIP_RAM, 0, 0x01, 16, 0xFFFF },
    ROWS_ONLY
};

/* The OBC1's: its RAM through the chip at 6000h-7FFFh, and in 70h-71h (twice a bank). */
#define OBC1_ROW(lo, hi, from, to) { lo, hi, from, to, SNES_CART_CHIP, 0, 0, 0, 0x1FFF }
static const MapRow OBC1[] = {
    OBC1_ROW(0x00, 0x3F, 0x6000, 0x7FFF), OBC1_ROW(0x80, 0xBF, 0x6000, 0x7FFF),
    OBC1_ROW(0x70, 0x71, 0x6000, 0x7FFF), OBC1_ROW(0xF0, 0xF1, 0x6000, 0x7FFF),
    OBC1_ROW(0x70, 0x71, 0xE000, 0xFFFF), OBC1_ROW(0xF0, 0xF1, 0xE000, 0xFFFF),
    { 0x00, 0x3F, 0x8000, 0xFFFF, SNES_CART_ROM, 0, 0x3F, 15, 0x7FFF },
    { 0x80, 0xBF, 0x8000, 0xFFFF, SNES_CART_ROM, 0, 0x3F, 15, 0x7FFF },
    ROWS_ONLY
};

/* The S-DD1's: its registers (the offset their number), the ROM as LoROM's halves (the
 * chip's windows on the pages), C0h-FFh through the chip (the offset the address), the
 * SRAM at 6000h-7FFFh and in 70h-73h. */
static const MapRow SDD1[] = {
    { 0x00, 0x3F, 0x4800, 0x480F, SNES_CART_CHIP, 0, 0, 0, 0x000F },
    { 0x80, 0xBF, 0x4800, 0x480F, SNES_CART_CHIP, 0, 0, 0, 0x000F },
    { 0x00, 0x3F, 0x6000, 0x7FFF, SNES_CART_SRAM, 0, 0, 0, 0x1FFF },
    { 0x80, 0xBF, 0x6000, 0x7FFF, SNES_CART_SRAM, 0, 0, 0, 0x1FFF },
    { 0x70, 0x73, 0x0000, 0xFFFF, SNES_CART_SRAM, 0, 0x03, 16, 0xFFFF },
    { 0x00, 0x3F, 0x8000, 0xFFFF, SNES_CART_ROM, 0, 0x3F, 15, 0x7FFF },
    { 0x80, 0xBF, 0x8000, 0xFFFF, SNES_CART_ROM, 0, 0x3F, 15, 0x7FFF },
    { 0xC0, 0xFF, 0x0000, 0xFFFF, SNES_CART_CHIP, 0, 0xFF, 16, 0xFFFF },
    ROWS_ONLY
};

/* Sharp's clock: 2800h-2801h, before the map's rows. */
static const MapRow SRTC[] = {
    { 0x00, 0x3F, 0x2800, 0x2801, SNES_CART_CHIP, 0, 0, 0, 0x0001 },
    { 0x80, 0xBF, 0x2800, 0x2801, SNES_CART_CHIP, 0, 0, 0, 0x0001 },
    ROWS_END
};

/* The SPC7110's, all through the chip: its registers (the offset their number), 50h's and
 * 58h's banks as 4800h and 4808h, Epson's clock (40h-42h), the RAM, the ROM (the offset the
 * address: the chip's banks on the pages) and the 7 MB board's expansion at 40h-4Fh. */
#define SPC7110_ROW(lo, hi, from, to, base, and) \
    { lo, hi, from, to, SNES_CART_CHIP, base, 0, 0, and }
#define SPC7110_ROM(lo, hi, from) { lo, hi, from, 0xFFFF, SNES_CART_CHIP, 0, 0xFF, 16, 0xFFFF }
static const MapRow SPC7110[] = {
    SPC7110_ROW(0x00, 0x3F, 0x4800, 0x4842, 0, 0xFF),
    SPC7110_ROW(0x80, 0xBF, 0x4800, 0x4842, 0, 0xFF),
    SPC7110_ROW(0x50, 0x50, 0x0000, 0xFFFF, 0x00, 0),
    SPC7110_ROW(0x58, 0x58, 0x0000, 0xFFFF, 0x08, 0),
    { 0x00, 0x3F, 0x6000, 0x7FFF, SNES_CART_CHIP_RAM, 0, 0x3F, 13, 0x1FFF },
    { 0x80, 0xBF, 0x6000, 0x7FFF, SNES_CART_CHIP_RAM, 0, 0x3F, 13, 0x1FFF },
    SPC7110_ROM(0x00, 0x3F, 0x8000), SPC7110_ROM(0x80, 0xBF, 0x8000),
    SPC7110_ROM(0xC0, 0xFF, 0x0000), SPC7110_ROM(0x40, 0x4F, 0x0000),
    ROWS_ONLY
};

/* The Cx4's: its data RAM and interface through it at 6000h-7FFFh (the offset the low 13
 * bits), the ROM as LoROM's halves, the RAM in 70h-77h. */
static const MapRow CX4[] = {
    { 0x00, 0x3F, 0x6000, 0x7FFF, SNES_CART_CHIP, 0, 0, 0, 0x1FFF },
    { 0x80, 0xBF, 0x6000, 0x7FFF, SNES_CART_CHIP, 0, 0, 0, 0x1FFF },
    { 0x00, 0x3F, 0x8000, 0xFFFF, SNES_CART_ROM, 0, 0x3F, 15, 0x7FFF },
    { 0x80, 0xBF, 0x8000, 0xFFFF, SNES_CART_ROM, 0, 0x3F, 15, 0x7FFF },
    { 0x70, 0x77, 0x0000, 0x7FFF, SNES_CART_SRAM, 0, 0x07, 15, 0x7FFF },
    ROWS_ONLY
};

/* The ST018's: its bridge at 3800h-38FFh, before the map's rows. */
static const MapRow ST018[] = {
    { 0x00, 0x3F, 0x3800, 0x38FF, SNES_CART_CHIP, 0, 0, 0, 0x00FF },
    { 0x80, 0xBF, 0x3800, 0x38FF, SNES_CART_CHIP, 0, 0, 0, 0x00FF },
    ROWS_END
};

static const MapRow NO_ROWS[] = { ROWS_END };

enum { BOARD_NONE, BOARD_NEC_LOROM, BOARD_NEC_LOROM_RAM, BOARD_NEC_LOROM_RAM_SMALL,
       BOARD_NEC_HIROM, BOARD_EXNEC_LOROM, BOARD_GSU, BOARD_SA1, BOARD_OBC1, BOARD_SDD1,
       BOARD_SRTC, BOARD_SPC7110, BOARD_CX4, BOARD_ST018 };

static const MapRow *const BOARDS[] = { NO_ROWS, NEC_LOROM, NEC_LOROM_RAM, NEC_LOROM_RAM_SMALL,
                                        NEC_HIROM, EXNEC_LOROM, GSU, SA1, OBC1, SDD1,
                                        SRTC, SPC7110, CX4, ST018 };

#define NEC_SMALL_ROM   0x100000u
#define NEC_APPENDED_AT   0x7FFFu  /* a µPD7725's firmware after the ROM: the size modulo 32 KB */
#define EXNEC_APPENDED_AT 0xFFFFu  /* a µPD96050's: modulo 64 KB */
#define EXNEC_RAM         0x1000u  /* the µPD96050's data RAM, kept by the battery */
#define GSU_RAM           0x8000u  /* the Super FX's RAM without an expanded header */
#define OBC1_RAM          0x2000u
#define CX4_APPENDED_AT   0x7FFFu  /* the Cx4's firmware after the ROM: the size modulo 32 KB */
#define ST018_APPENDED_AT 0x3FFFFu /* the ST018's: modulo 256 KB */

static const MapRow *const MAPS[] = { LOROM, HIROM, EXHIROM };
static const uint32_t HEADERS[] = { LOROM_HEADER, HIROM_HEADER, EXHIROM_HEADER };
/* The map mode byte's low nibbles each map takes (its high nibble 2, bit 4 FastROM's): LoROM
 * 20h, the S-DD1's 22h and the SA-1's 23h; HiROM 21h and the SPC7110's 2Ah; ExHiROM 25h. */
static const uint16_t MAP_MODES[] = { 0x000Du, 0x0402u, 0x0020u };

/* The coprocessors, by the chipset byte's high nibble (low nibble 3 or more). */
static const char *const COPROCESSORS[16] = {
    "DSP", "Super FX", "OBC1", "SA-1", "S-DD1", "S-RTC", "unknown", "unknown",
    "unknown", "unknown", "unknown", "unknown", "unknown", "unknown", "Super Game Boy", NULL
};

/* Chipset Fxh's, by the expanded header's subtype. */
static const struct { uint8_t subtype; const char *name; } CUSTOM[] = {
    { 0x00, "SPC7110" }, { 0x01, "ST010 or ST011" }, { 0x02, "ST018" }, { 0x10, "Cx4" }
};

static const char *coprocessor(const uint8_t *h)
{
    size_t i;
    if (COPROCESSORS[h[H_CHIPSET] >> 4] != NULL) {
        return COPROCESSORS[h[H_CHIPSET] >> 4];
    }
    for (i = 0; i < CORE_ARRAY_COUNT(CUSTOM); i++) {
        if (CUSTOM[i].subtype == h[H_SUBTYPE]) {
            return CUSTOM[i].name;
        }
    }
    return "unknown";
}

/* The reset vector's first opcode, as a game's would be. */
static const uint8_t LIKELY[] = { 0x78, 0x18, 0x38, 0x9C, 0x4C, 0x5C };
static const uint8_t PLAUSIBLE[] = { 0xC2, 0xE2, 0xAD, 0xAE, 0xAC, 0xAF, 0xA9, 0xA2, 0xA0,
                                     0x20, 0x22 };
static const uint8_t IMPLAUSIBLE[] = { 0x40, 0x60, 0x6B, 0xCD, 0xEC, 0xCC };
static const uint8_t UNLIKELY[] = { 0x00, 0x02, 0xDB, 0x42, 0xFF };

static bool listed(const uint8_t *list, size_t count, uint8_t op)
{
    size_t i;
    for (i = 0; i < count; i++) {
        if (list[i] == op) {
            return true;
        }
    }
    return false;
}

/* How much the header at `at` looks like a game's for map `map`. */
static int score(const uint8_t *rom, uint32_t size, uint32_t at, SnesMap map)
{
    const uint8_t *h = rom + at;
    unsigned reset, checksum, complement;
    uint8_t op;
    int s = 0;
    if (at + 0x40u > size) {
        return -1;
    }
    reset = h[H_RESET] | (unsigned)h[H_RESET + 1] << 8;
    if (reset < 0x8000u) {
        return 0;
    }
    op = rom[(at & ~0x7FFFu) | (reset & 0x7FFFu)];
    s += listed(LIKELY, sizeof LIKELY, op) ? 8 : 0;
    s += listed(PLAUSIBLE, sizeof PLAUSIBLE, op) ? 4 : 0;
    s -= listed(IMPLAUSIBLE, sizeof IMPLAUSIBLE, op) ? 4 : 0;
    s -= listed(UNLIKELY, sizeof UNLIKELY, op) ? 8 : 0;
    checksum = h[H_CHECKSUM] | (unsigned)h[H_CHECKSUM + 1] << 8;
    complement = h[H_COMPLEMENT] | (unsigned)h[H_COMPLEMENT + 1] << 8;
    s += checksum + complement == 0xFFFFu ? 4 : 0;
    s += (h[H_MAP] & 0xE0u) == 0x20u && (MAP_MODES[map] >> (h[H_MAP] & 15u)) & 1u ? 2 : 0;
    s += h[H_DEVELOPER] == 0x33u ? 2 : 0;
    s += h[H_CHIPSET] < 0x08u ? 1 : 0;
    s += h[H_ROM_SIZE] < 0x10u ? 1 : 0;
    s += h[H_SRAM_SIZE] < 0x08u ? 1 : 0;
    s += h[H_REGION] < 0x14u ? 1 : 0;
    return s < 0 ? 0 : s;
}

/* A coprocessor's board, from the header `h`: its chip, its rows, its firmware (appended to
 * the ROM: taken off `size`), its RAM (`ram` and `battery` the header's to start with). */
typedef bool (*BoardFn)(SnesCart *cart, const uint8_t *h, size_t *size, uint32_t *ram,
                        bool *battery);

/* The firmware appended to the ROM, when the size modulo `at` + 1 is the firmware's: taken
 * off `size` and the ROM. */
static void take_appended(SnesCart *cart, size_t *size, size_t at)
{
    size_t appended = cart->firmware->size;
    if ((*size & at) != appended) {
        return;
    }
    *size -= appended;
    snes_cart_set_firmware(cart, cart->rom + *size);
    memset(cart->rom + *size, 0, cart->rom_size - *size);
    cart->rom_size = ((uint32_t)*size + PAGE - 1u) & ~(PAGE - 1u);
}

/* NEC's DSPs: the µPD7725's boards (chipset 03h-05h), the µPD96050's (F5h, F6h). */
static bool nec_board(SnesCart *cart, const uint8_t *h, size_t *size, uint32_t *ram,
                      bool *battery)
{
    bool ex = (h[H_CHIPSET] >> 4) == 0xFu;
    if (ex && cart->map != SNES_MAP_LOROM) {
        return false;
    }
    cart->chip = SNES_CHIP_NECDSP;
    cart->firmware = snes_necdsp_firmware(h, ex);
    take_appended(cart, size, ex ? EXNEC_APPENDED_AT : NEC_APPENDED_AT);
    *battery = *ram != 0 && (h[H_CHIPSET] & 0x0Fu) == 5u;
    if (ex) {   /* its RAM the chip's, the battery's */
        cart->board = BOARD_EXNEC_LOROM;
        *ram = EXNEC_RAM;
        *battery = true;
    } else if (cart->map != SNES_MAP_LOROM) {
        cart->board = BOARD_NEC_HIROM;
    } else if (*ram == 0) {
        cart->board = BOARD_NEC_LOROM;
    } else {
        cart->board = *size <= NEC_SMALL_ROM ? BOARD_NEC_LOROM_RAM_SMALL : BOARD_NEC_LOROM_RAM;
    }
    return true;
}

/* The Super FX's (chipset 13h-15h, 1Ah): its RAM the expanded header's (32 KB without,
 * as Star Fox's), kept with chipset 15h and 1Ah. */
static bool gsu_board(SnesCart *cart, const uint8_t *h, size_t *size, uint32_t *ram,
                      bool *battery)
{
    unsigned log = h[H_DEVELOPER] == 0x33u ? h[H_EXPANSION_RAM] & 15u : 0u;
    CORE_UNUSED(size);
    cart->chip = SNES_CHIP_SUPERFX;
    cart->board = BOARD_GSU;
    *ram = log == 0 ? GSU_RAM : 1024u << CORE_MIN(log, MAX_SRAM_LOG);
    *battery = (h[H_CHIPSET] & 0x0Fu) == 5u || (h[H_CHIPSET] & 0x0Fu) == 0xAu;
    return true;
}

/* The SA-1's (chipset 33h-36h): its BW-RAM the header's, kept with a battery. */
static bool sa1_board(SnesCart *cart, const uint8_t *h, size_t *size, uint32_t *ram,
                      bool *battery)
{
    CORE_UNUSED(size);
    cart->chip = SNES_CHIP_SA1;
    cart->board = BOARD_SA1;
    *battery = *ram != 0 && ((h[H_CHIPSET] & 0x0Fu) == 5u || (h[H_CHIPSET] & 0x0Fu) == 6u);
    return true;
}

/* The OBC1's (chipset 25h): its 8 KB of RAM, kept. */
static bool obc1_board(SnesCart *cart, const uint8_t *h, size_t *size, uint32_t *ram,
                       bool *battery)
{
    CORE_UNUSED(h);
    CORE_UNUSED(size);
    if (cart->map != SNES_MAP_LOROM) {
        return false;
    }
    cart->chip = SNES_CHIP_OBC1;
    cart->board = BOARD_OBC1;
    *ram = OBC1_RAM;
    *battery = true;
    return true;
}

/* The S-DD1's (chipset 43h, 45h): its SRAM the header's, kept with 45h. */
static bool sdd1_board(SnesCart *cart, const uint8_t *h, size_t *size, uint32_t *ram,
                       bool *battery)
{
    CORE_UNUSED(size);
    if (cart->map != SNES_MAP_LOROM) {
        return false;
    }
    cart->chip = SNES_CHIP_SDD1;
    cart->board = BOARD_SDD1;
    *battery = *ram != 0 && (h[H_CHIPSET] & 0x0Fu) == 5u;
    return true;
}

/* Sharp's clock (chipset 55h): on the map's board, its SRAM kept. */
static bool srtc_board(SnesCart *cart, const uint8_t *h, size_t *size, uint32_t *ram,
                       bool *battery)
{
    CORE_UNUSED(h);
    CORE_UNUSED(size);
    cart->chip = SNES_CHIP_SRTC;
    cart->board = BOARD_SRTC;
    *battery = *ram != 0;
    return true;
}

/* The SPC7110's (chipset F5h, F9h with Epson's clock; HiROM): its RAM the header's, kept
 * with the battery (and the clock). */
static bool spc7110_board(SnesCart *cart, const uint8_t *h, size_t *size, uint32_t *ram,
                          bool *battery)
{
    unsigned low = h[H_CHIPSET] & 0x0Fu;
    CORE_UNUSED(size);
    if (cart->map != SNES_MAP_HIROM || (low != 5u && low != 9u) ||
        cart->rom_size <= SNES_SPC7110_PROGRAM) {
        return false;
    }
    cart->chip = SNES_CHIP_SPC7110;
    cart->board = BOARD_SPC7110;
    cart->clock = low == 9u;
    *battery = *ram != 0;
    return true;
}

/* The Cx4's (chipset F3h, subtype 10h; LoROM): its firmware the user's or appended, its RAM
 * the header's, kept with the battery. */
static bool cx4_board(SnesCart *cart, const uint8_t *h, size_t *size, uint32_t *ram,
                      bool *battery)
{
    CORE_UNUSED(h);
    if (cart->map != SNES_MAP_LOROM) {
        return false;
    }
    cart->chip = SNES_CHIP_CX4;
    cart->board = BOARD_CX4;
    cart->firmware = &snes_cx4_firmware;
    take_appended(cart, size, CX4_APPENDED_AT);
    *battery = *ram != 0;
    return true;
}

/* The ST018's (chipset Fxh, subtype 02h; LoROM): its firmware the user's or appended, the
 * map's SRAM, kept with the battery. */
static bool st018_board(SnesCart *cart, const uint8_t *h, size_t *size, uint32_t *ram,
                        bool *battery)
{
    CORE_UNUSED(h);
    if (cart->map != SNES_MAP_LOROM) {
        return false;
    }
    cart->chip = SNES_CHIP_ST018;
    cart->board = BOARD_ST018;
    cart->firmware = &snes_st018_firmware;
    take_appended(cart, size, ST018_APPENDED_AT);
    *battery = *ram != 0;
    return true;
}

/* Chipset Fxh: the board by the expanded header's subtype. */
static bool custom_board(SnesCart *cart, const uint8_t *h, size_t *size, uint32_t *ram,
                         bool *battery)
{
    switch (h[H_SUBTYPE]) {
    case 0x00: return spc7110_board(cart, h, size, ram, battery);
    case 0x01: return nec_board(cart, h, size, ram, battery);
    case 0x02: return st018_board(cart, h, size, ram, battery);
    case 0x10: return cx4_board(cart, h, size, ram, battery);
    default: return false;
    }
}

/* The boards by the chipset's high nibble (its low nibble 3 or more). */
static const BoardFn BOARD_FNS[16] = {
    nec_board, gsu_board, obc1_board, sa1_board, sdd1_board, srtc_board, NULL, NULL,
    NULL, NULL, NULL, NULL, NULL, NULL, NULL, custom_board
};

void snes_cart_set_firmware(SnesCart *cart, const uint8_t *data)
{
    core_free(cart->firmware_data);
    cart->firmware_data = (uint8_t *)core_alloc(cart->firmware->size);
    memcpy(cart->firmware_data, data, cart->firmware->size);
}

const char *snes_cart_chip_name(const SnesCart *cart)
{
    static const char *const NAMES[SNES_CHIPS] = { NULL, NULL, "Super FX", "SA-1", "OBC1",
                                                   "S-DD1", "S-RTC", "SPC7110" };
    return cart->firmware != NULL ? cart->firmware->name : NAMES[cart->chip];
}

CoreStatus snes_cart_load(SnesCart *cart, const uint8_t *data, size_t size, CoreError *error)
{
    const uint8_t *h;
    uint32_t rom_size;
    int best = -1;
    unsigned map, i;
    uint8_t chipset, sram_log, region;
    uint32_t sram_size;
    bool battery;
    memset(cart, 0, sizeof *cart);
    if (size % 1024u == SNES_COPIER_HEADER) {
        data += SNES_COPIER_HEADER;
        size -= SNES_COPIER_HEADER;
    }
    if (size < 0x8000u || size > 0x800000u) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "not a Super Nintendo ROM: %u bytes", (unsigned)size);
    }
    rom_size = ((uint32_t)size + PAGE - 1u) & ~(PAGE - 1u);
    cart->rom = (uint8_t *)core_alloc_zero(rom_size);
    memcpy(cart->rom, data, size);
    cart->rom_size = rom_size;
    for (map = 0; map < CORE_ARRAY_COUNT(HEADERS); map++) {
        int s = score(cart->rom, rom_size, HEADERS[map], (SnesMap)map);
        if (s > best) {
            best = s;
            cart->map = (SnesMap)map;
        }
    }
    h = cart->rom + HEADERS[cart->map];
    chipset = h[H_CHIPSET];
    sram_log = h[H_SRAM_SIZE];
    sram_size = sram_log != 0 && sram_log <= MAX_SRAM_LOG ? 1024u << sram_log : 0;
    battery = sram_size != 0 && (chipset & 0x0Fu) == 2u;
    if ((chipset & 0x0Fu) >= 3u && (BOARD_FNS[chipset >> 4] == NULL ||
                                    !BOARD_FNS[chipset >> 4](cart, h, &size, &sram_size,
                                                             &battery))) {
        const char *chip = coprocessor(h);
        snes_cart_free(cart);
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "the game needs a coprocessor not emulated yet (%s)", chip);
    }
    if (sram_size != 0) {
        cart->sram_size = sram_size;
        cart->sram = (uint8_t *)core_alloc(cart->sram_size);
        memset(cart->sram, 0xFF, cart->sram_size);
    }
    cart->battery = battery;
    region = h[H_REGION];
    cart->pal = (region >= 0x02u && region <= 0x0Cu) || region == 0x11u;
    cart->fastrom = (h[H_MAP] & 0x10u) != 0;
    for (i = 0; i < SNES_CART_TITLE_SIZE; i++) {
        uint8_t ch = h[i];
        cart->title[i] = ch >= 0x20u && ch < 0x7Fu ? (char)ch : ' ';
    }
    for (i = SNES_CART_TITLE_SIZE; i > 0 && cart->title[i - 1] == ' '; i--) {
        cart->title[i - 1] = '\0';
    }
    return CORE_STATUS_OK;
}

void snes_cart_free(SnesCart *cart)
{
    core_free(cart->rom);
    core_free(cart->sram);
    core_free(cart->firmware_data);
    memset(cart, 0, sizeof *cart);
}

SnesCartArea snes_cart_decode(const SnesCart *cart, uint32_t address, uint32_t *offset)
{
    const MapRow *const rows[2] = { BOARDS[cart->board], MAPS[cart->map] };
    unsigned bank = address >> 16, addr = address & 0xFFFFu, i;
    for (i = 0; i < 2u; i++) {
        const MapRow *row;
        for (row = rows[i]; row->addr_hi != 0; row++) {
            uint32_t at;
            if (bank < row->bank_lo || bank > row->bank_hi || addr < row->addr_lo ||
                addr > row->addr_hi) {
                continue;
            }
            at = row->base + ((bank & row->bank_and) << row->bank_shift) + (addr & row->addr_and);
            if (row->area == SNES_CART_NONE) {
                return SNES_CART_NONE;
            }
            if (row->area != SNES_CART_CHIP) {
                uint32_t size = row->area == SNES_CART_ROM ? cart->rom_size : cart->sram_size;
                if (size == 0) {
                    continue;
                }
                at = emu_rom_mirror(at, size);
            }
            *offset = at;
            return row->area;
        }
    }
    return SNES_CART_NONE;
}
