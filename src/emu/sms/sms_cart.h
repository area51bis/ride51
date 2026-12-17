/*
 * emu/sms/sms_cart.h - The Master System's cartridges and cards (17 §5,
 * D-099).
 *
 * A ROM (a `.sms` file without the 512 bytes copiers put before some) in
 * 16 KB banks, seen at 0000h, 4000h and 8000h through its mapper, each a
 * row of a table (the registers' addresses, the start-up banks, a fixed
 * first kilobyte):
 * - none: the ROM at 0000h, up to 48 KB (a card: up to 32 KB);
 * - Sega (315-5235): FFFDh, FFFEh, FFFFh the banks (written to the RAM
 *   too), the first 1 KB always bank 0's; FFFCh bit 3 the cartridge's
 *   RAM at 8000h-BFFFh, bit 2 which 16 KB of it; start-up 0, 1, 2;
 * - Codemasters: a write to 0000h, 4000h or 8000h the bank there; start-up
 *   0, 1, 0; 4000h's bit 7 its 8 KB of RAM at A000h-BFFFh;
 * - Korean: A000h the bank at 8000h; 0000h-7FFFh banks 0 and 1;
 * - the SG-1000's and SC-3000's ROMs with RAM always on (D-122, MAME's
 *   sega8): The Castle (8 KB at 8000h-9FFFh), Othello (2 KB there,
 *   mirrored), BASIC Level 3 (32 KB: 16 KB at 8000h, 16 KB at C000h over
 *   the machine's), the Music Editor (8 KB at 8000h, 2 KB at C000h),
 *   Dahjee's type A (8 KB at 2000h-3FFFh, 1 KB at C000h) and type B (8 KB
 *   at C000h). A RAM smaller than its window is mirrored in it.
 * - the ColecoVision's MegaCart (D-127): 16 KB banks, the last at 8000h,
 *   the one at C000h chosen by reading FFC0h-FFFFh (the machine's: its
 *   cartridge is at 8000h-FFFFh, the rows' slots are not its).
 * A bank number beyond the ROM wraps (its banks rounded up to a power of
 * two, as the address lines are).
 *
 * The mapper is the user's or guessed (sms_cart_guess); a guess is marked
 * so the front end says it. The cartridge's RAM (battery-backed) is the
 * front end's to keep (17 §5): sms_cart_ram, its size the mapper's.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_SMS_SMS_CART_H
#define EMU_SMS_SMS_CART_H

#include "core/status.h"

CORE_EXTERN_C_BEGIN

#define SMS_BANK_SIZE  0x4000u
#define SMS_CART_MAX   (4u * 1024u * 1024u)   /* the largest ROM taken */
#define SMS_CART_RAM   0x8000u                /* the most RAM: the Sega mapper's two 16 KB banks */
#define SMS_HALF_SIZE  0x2000u
#define SMS_HIGH_AT    0xC000u                /* a cartridge's RAM over the machine's */
#define SMS_CARD_MAX   0x8000u
#define SMS_PLAIN_MAX  0xC000u                /* without a mapper: 0000h-BFFFh */

typedef enum SmsMapper {
    SMS_MAPPER_NONE,
    SMS_MAPPER_SEGA,
    SMS_MAPPER_CODEMASTERS,
    SMS_MAPPER_KOREAN,
    SMS_MAPPER_CASTLE,
    SMS_MAPPER_OTHELLO,
    SMS_MAPPER_BASIC,
    SMS_MAPPER_MUSIC,
    SMS_MAPPER_DAHJEE_A,
    SMS_MAPPER_DAHJEE_B,
    SMS_MAPPER_MEGACART,
    SMS_MAPPER_COUNT
} SmsMapper;

/* Guess: sms_cart_open finds the mapper. */
#define SMS_MAPPER_GUESS SMS_MAPPER_COUNT

/* A mapper, as data. */
typedef struct SmsMapperInfo {
    const char *id;          /* "sega", for --mapper */
    const char *label;       /* "Sega", as the title says it */
    bool        has_reg[3];  /* each 16 KB slot's bank has a register ... */
    uint16_t    reg[3];      /* ... at this address */
    uint8_t     start[3];    /* the banks at power on */
    uint16_t    fixed;       /* the bytes from 0000h that always read bank 0 */
    uint16_t    control;     /* the RAM's control register (0: none, the RAM always on; it may
                              * be a bank's too) */
    uint8_t     ram_on;      /* its bit that shows the RAM */
    uint8_t     ram_bank;    /* its bit that chooses the RAM's second 16 KB (0: none) */
    uint16_t    ram_at;      /* where the RAM shows below C000h, from here ... */
    uint16_t    ram_end;     /* ... to here (0: nowhere) */
    uint16_t    ram_size;    /* the RAM's bytes (0: none) */
    uint16_t    high_at;     /* the RAM's byte at C000h, over the machine's RAM ... */
    uint16_t    high_mask;   /* ... mirrored to FFFFh by this mask (0: not there) */
    bool        battery;     /* the RAM kept with the power off (a save file) */
} SmsMapperInfo;

extern const SmsMapperInfo sms_mappers[SMS_MAPPER_COUNT];

typedef struct SmsCart {
    uint8_t  *rom;           /* the ROM, its banks a power of two (repeated to fill them) */
    size_t    size;          /* the file's (without a copier's header) */
    uint32_t  bank_mask;     /* the banks less one */
    SmsMapper mapper;
    bool      guessed;       /* the mapper was guessed */
    bool      card;          /* a card (no mapper, the card slot) */
    uint8_t   bank[3];       /* the bank seen at 0000h, 4000h, 8000h */
    uint8_t   control;       /* the RAM's control register's last value */
    bool      ram_used;      /* the program has turned its RAM on (worth keeping) */
    uint8_t   ram_space[SMS_BANK_SIZE + SMS_CART_RAM];   /* the RAM after 16 KB (sms_cart_ram) */
} SmsCart;

/* The cartridge's RAM (the mapper's ram_size bytes). The 16 KB before it in ram_space let
 * any address's byte have a 16 KB page's base inside the array. */
CORE_INLINE uint8_t *sms_cart_ram(SmsCart *cart)
{
    return cart->ram_space + SMS_BANK_SIZE;
}

/* A cartridge (or, `card`, a card) of ROM `data`, with `mapper` (SMS_MAPPER_GUESS:
 * guessed); a copier's 512-byte header is skipped. False with why in `error` (empty, too
 * big, a card of more than 32 KB, more than 48 KB without a mapper). */
CoreStatus sms_cart_open(SmsCart *cart, const uint8_t *data, size_t size, SmsMapper mapper,
                         bool card, CoreError *error);
void       sms_cart_close(SmsCart *cart);

/* The mapper's start-up banks (power on). */
void sms_cart_reset(SmsCart *cart);

/* A write at `address` (the CPU's); true if a register took it (the banks or the RAM's
 * control changed: the machine maps again). */
bool sms_cart_write(SmsCart *cart, uint16_t address, uint8_t value);

/* Whether 16 KB slot `slot` (0-2) has a register of the mapper (the machine watches its
 * writes). */
bool sms_cart_watches(const SmsCart *cart, unsigned slot);

/* Slot `slot`'s 16 KB as the CPU reads them (the fixed first kilobyte aside, the machine's):
 * a 16 KB page's base; `ram` the same base when the RAM fills the slot (written), else NULL.
 * With the RAM in only half the slot (sms_cart_split) the ROM's bank. */
const uint8_t *sms_cart_slot(SmsCart *cart, unsigned slot, uint8_t **ram);

/* Whether slot `slot` is not one memory now (Codemasters' RAM at A000h, a RAM mirrored in its
 * window): the machine maps each access (sms_cart_half). */
bool sms_cart_split(const SmsCart *cart, unsigned slot);

/* CPU address `address`'s memory, as a 16 KB page's base (sms_cart_slot's). */
const uint8_t *sms_cart_half(SmsCart *cart, uint16_t address, uint8_t **ram);

/* The page's base of address `address` (C000h-FFFFh) in the cartridge's RAM there, or NULL
 * where the machine's own RAM is. */
uint8_t *sms_cart_high(SmsCart *cart, uint16_t address);

/* The ROM's offset the CPU reads at `address` (below C000h: the banks, the fixed first
 * kilobyte bank 0's), or -1 where the cartridge's RAM is. */
long sms_cart_rom_offset(const SmsCart *cart, uint16_t address);

/* The mapper a ROM most likely has: Codemasters by its header at 7FE0h (its checksum and
 * the checksum's complement), Korean by its writes to A000h, Sega above 48 KB; the SG-1000's
 * and SC-3000's with RAM by their texts (MAME's), Dahjee's by their writes to 2000h-3FFFh
 * and D000h-FFFFh (2000h-3FFFh empty); else none. */
SmsMapper sms_cart_guess(const uint8_t *data, size_t size);

/* The mapper a ColecoVision's cartridge of `size` bytes has: the MegaCart over 32 KB. */
SmsMapper sms_cart_guess_coleco(size_t size);

/* The mapper of an id (case-insensitive), or SMS_MAPPER_COUNT. */
SmsMapper sms_mapper_find(const char *id);

#define SMS_REGION_GG 5u          /* a header's regions from here up: the Game Gear's */

/* The header ("TMR SEGA" at 7FF0h, 3FF0h or 1FF0h): its region (3 SMS Japan, 4 SMS export,
 * 5-7 Game Gear: SMS_REGION_GG) and whether its checksum is right (the export BIOS's sum),
 * or false if there is none. */
bool sms_cart_header(const SmsCart *cart, unsigned *region, bool *checksum_ok);

CORE_EXTERN_C_END

#endif /* EMU_SMS_SMS_CART_H */
