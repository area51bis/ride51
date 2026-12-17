/*
 * emu/md/md_cart.h - Mega Drive cartridges (21 §5, D-149).
 *
 * A ROM file: raw (.md, .bin, .gen) or a Super Magic Drive's (.smd: a
 * 512-byte header, then 16 KB blocks of the odd bytes before the even
 * ones); a copier's 512-byte header before a raw ROM is skipped too. The
 * header at 100h gives the titles, the regions (old-style letters J, U, E
 * or a new-style hex digit) and the SRAM ("RA" at 1B0h: its type byte,
 * its first and last addresses): on the odd or the even bytes, or on
 * both, battery-backed or not; the type E8h a serial EEPROM.
 *
 * Boards the header does not describe are known by the game's serial (at
 * 180h; its checksum and initial stack pointer too where serials repeat),
 * as data: the SRAM of games without "RA" or with a wrong one, the serial
 * EEPROMs (emu/eeprom24): the chip and how the board wires it
 * (MdEepromWiring), and Codemasters' J-Cart (two more pad ports: their TH
 * bit 0 written at 380000h-3FFFFFh, read there as port 3's pins in the low
 * byte, port 4's 0-5 in the high), after Eke-Eke's notes on the boards
 * (Genesis Plus GX's tables).
 *
 * The ROM is mirrored over 000000h-3FFFFFh as the boards' address lines do
 * (emu_rom_mirror). The SRAM is there while A130F1h's bit 0 says so, or always
 * when it is past the ROM's end. A ROM larger than 4 MB has Sega's mapper:
 * eight windows of 512 KB, the first fixed, each of the others given its
 * bank by A130F3h-A130FFh.
 *
 * Thread-safety: none.
 */
#ifndef EMU_MD_MD_CART_H
#define EMU_MD_MD_CART_H

#include "core/status.h"
#include "emu/common/emu_rom.h"
#include "emu/eeprom24/eeprom24.h"

CORE_EXTERN_C_BEGIN

#define MD_CART_TITLE_SIZE 48
#define MD_COPIER_HEADER   512u
#define MD_CART_MAX        0x2000000u   /* 32 MB: the mapper's 64 banks */
#define MD_CART_WINDOW     0x80000u     /* the mapper's windows */
#define MD_CART_SPACE      0x400000u    /* the cartridge's part of the map */
#define MD_JCART_FIRST     0x380000u    /* the J-Cart's ports */

/* Where the SRAM's bytes are on the 16-bit bus. */
typedef enum MdSramBus {
    MD_SRAM_NONE,
    MD_SRAM_ODD,      /* one a word, the low byte (the usual) */
    MD_SRAM_EVEN,     /* one a word, the high byte */
    MD_SRAM_WORD      /* both */
} MdSramBus;

/* The boards with a serial EEPROM: how its lines reach the bus. */
typedef enum MdEepromBoard {
    MD_EEPROM_NONE,
    MD_EEPROM_SEGA,          /* 200000h-3FFFFFh: SCL D1, SDA D0 */
    MD_EEPROM_EA,            /* 200000h-3FFFFFh: SCL D6, SDA D7 */
    MD_EEPROM_ACCLAIM16,   /* 200000h-3FFFFFh: SCL D1, SDA D0 in, D1 out */
    MD_EEPROM_ACCLAIM32,   /* 200000h-2FFFFFh: D0 SDA by the odd byte, SCL by the even;
                                a word's D0 the ROM (1) or the chip (0) read there */
    MD_EEPROM_CODEMASTERS,   /* written at 300000h-37FFFFh (SCL D1, SDA D0), read at
                                380000h-3FFFFFh (SDA D7) */
    MD_EEPROM_BOARD_COUNT
} MdEepromBoard;

typedef struct MdEepromWiring {
    uint32_t write_first, write_last;   /* where the lines are written */
    uint32_t read_first, read_last;     /* where SDA is read */
    uint8_t  scl, sda, out;             /* the data bits of SCL, SDA written, SDA read */
    bool     odd_only;                  /* a byte written only by /LWR (the odd address) */
    bool     split;                     /* Acclaim's 32 Mbit board (MD_EEPROM_ACCLAIM32) */
    uint16_t rest;                      /* the read word's other bits */
} MdEepromWiring;

const MdEepromWiring *md_cart_eeprom_wiring(MdEepromBoard board);

typedef struct MdCart {
    uint8_t  *rom;           /* the 68000's order (big-endian) */
    uint32_t  rom_size;      /* rounded up to 4 KB (the CPU's pages), zeros added */
    uint8_t  *sram;          /* the SRAM's or the EEPROM's bytes (the save); NULL without */
    uint32_t  sram_size;
    uint32_t  sram_start;    /* its first address (even) and its last */
    uint32_t  sram_end;
    MdSramBus sram_bus;      /* MD_SRAM_NONE: no SRAM (an EEPROM's bytes, or none) */
    MdEepromBoard eeprom;    /* MD_EEPROM_NONE without */
    Ee24Type  eeprom_type;
    bool      jcart;         /* Codemasters' J-Cart: pads 3 and 4 */
    bool      battery;       /* the SRAM kept */
    bool      sram_always;   /* past the ROM: mapped whatever A130F1h says */
    bool      mapper;        /* Sega's: more than 4 MB */
    unsigned  regions;       /* MD_REGION_*; 0: the header names none */
    uint16_t  checksum;      /* the header's, at 18Eh */
    bool      checksum_ok;   /* the words from 200h to the end add up to it */
    char      title[MD_CART_TITLE_SIZE + 1];   /* the overseas name, or Japan's; spaces cut */
} MdCart;

/* Loads a ROM file's bytes (copied). On failure `cart` is left empty. */
CoreStatus md_cart_load(MdCart *cart, const uint8_t *data, size_t size, CoreError *error);
void       md_cart_free(MdCart *cart);

/* Whether `address` (24 bits) is in the SRAM's window. */
CORE_INLINE bool md_cart_in_sram(const MdCart *cart, uint32_t address)
{
    return cart->sram_bus != MD_SRAM_NONE && address >= cart->sram_start
        && address <= cart->sram_end;
}

/* The SRAM's byte of `address` in its window (md_cart_in_sram), or -1 if the bus has no
 * byte of it there (the even byte of odd-only SRAM). */
long md_cart_sram_offset(const MdCart *cart, uint32_t address);

CORE_EXTERN_C_END

#endif /* EMU_MD_MD_CART_H */
