/*
 * emu/snes/snes_cart.h - Super Nintendo cartridges (20 §5, D-138).
 *
 * A ROM file (.sfc, .smc: a copier's 512-byte header skipped) whose
 * header is found at 7FC0h (LoROM), FFC0h (HiROM) or 40FFC0h (ExHiROM)
 * by its score: the reset vector's first opcode, the checksum and its
 * complement, the map mode byte, the other fields' plausible values. The
 * header gives the SRAM's size and the region, and the coprocessor:
 * NEC's DSPs (the µPD7725's DSP-1 to DSP-4, the µPD96050's ST010 and
 * ST011) on their boards' maps, their firmware chosen by the title as
 * bsnes does (the user's file, or appended to the ROM as some dumps
 * have it); the other coprocessors' games are refused (20 §9), saying
 * which chip they need.
 *
 * The map is data: rows of banks and addresses, each a ROM's or the
 * SRAM's window with its offset, the first row that matches winning. A
 * ROM or SRAM whose size is not a power of two is mirrored as the
 * boards' address lines do (emu_rom_mirror).
 *
 * Thread-safety: none.
 */
#ifndef EMU_SNES_SNES_CART_H
#define EMU_SNES_SNES_CART_H

#include "core/status.h"
#include "emu/common/emu_rom.h"

CORE_EXTERN_C_BEGIN

#define SNES_CART_TITLE_SIZE 21
#define SNES_COPIER_HEADER   512u

typedef enum SnesMap {
    SNES_MAP_LOROM,
    SNES_MAP_HIROM,
    SNES_MAP_EXHIROM
} SnesMap;

typedef enum SnesCartArea {
    SNES_CART_NONE,      /* nothing: open bus */
    SNES_CART_ROM,
    SNES_CART_SRAM,
    SNES_CART_CHIP,      /* the coprocessor's ports: the offset its address lines */
    SNES_CART_CHIP_RAM   /* the coprocessor's RAM (the SRAM's bytes), through the chip */
} SnesCartArea;

typedef enum SnesChip {
    SNES_CHIP_NONE,
    SNES_CHIP_NECDSP,    /* µPD7725, µPD96050 (snes_necdsp) */
    SNES_CHIP_SUPERFX,   /* the GSU (snes_superfx) */
    SNES_CHIP_SA1,       /* snes_sa1 */
    SNES_CHIP_OBC1,      /* snes_obc1 */
    SNES_CHIP_SDD1,      /* snes_sdd1 */
    SNES_CHIP_SRTC,      /* Sharp's clock (snes_srtc) */
    SNES_CHIP_SPC7110,   /* snes_spc7110; Epson's clock (snes_ertc) with `clock` */
    SNES_CHIP_CX4,       /* snes_cx4 */
    SNES_CHIP_ST018,     /* snes_st018 */
    SNES_CHIPS
} SnesChip;

/* A coprocessor's firmware: the user's file (found by its SHA-1s), its chip's variant. */
typedef struct SnesFirmware {
    const char *name;     /* the chip's: "DSP-1B" */
    const char *file;     /* its usual file name: "dsp1b.rom" */
    size_t      size;
    const char *sha1s;    /* emu_rom.h's list */
    unsigned    variant;  /* the chip's revision */
    uint32_t    hz;       /* its oscillator */
} SnesFirmware;

typedef struct SnesCart {
    uint8_t *rom;
    uint32_t rom_size;      /* rounded up to 4 KB (the CPU's pages), zeros added */
    uint8_t *sram;          /* NULL without */
    uint32_t sram_size;
    bool     battery;       /* the SRAM kept (the chipset byte's ROM, RAM, battery) */
    SnesMap  map;
    SnesChip chip;
    unsigned board;         /* the coprocessor's rows of the map (snes_cart.c's) */
    bool     clock;         /* the coprocessor's board has a clock (the SPC7110's Epson) */
    const SnesFirmware *firmware;   /* NULL without */
    uint8_t *firmware_data;         /* NULL until given (snes_cart_set_firmware) */
    bool     pal;           /* the header's region */
    bool     fastrom;       /* the map mode's bit 4 (informative: MEMSEL decides) */
    char     title[SNES_CART_TITLE_SIZE + 1];   /* trailing spaces cut */
} SnesCart;

/* Loads a ROM file's bytes (copied). On failure `cart` is left empty. */
CoreStatus snes_cart_load(SnesCart *cart, const uint8_t *data, size_t size, CoreError *error);
void       snes_cart_free(SnesCart *cart);

/* The firmware's bytes (cart->firmware->size, copied). */
void snes_cart_set_firmware(SnesCart *cart, const uint8_t *data);

/* The coprocessor's name ("DSP-1B", "Super FX"), or NULL without one. */
const char *snes_cart_chip_name(const SnesCart *cart);

/* What the cartridge puts at a 24-bit address, and the offset in it. */
SnesCartArea snes_cart_decode(const SnesCart *cart, uint32_t address, uint32_t *offset);


CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_CART_H */
