/*
 * emu/msx/msx_cart.h - Cartridges: ROMs with or without a mapper (16 §5,
 * D-098).
 *
 * A ROM without a mapper (plain) is placed by its size and its header
 * ("AB", then INIT, STATEMENT, DEVICE, TEXT): up to 16 KB at 4000h, or at
 * 8000h when its INIT is there or it is a BASIC program (INIT 0, TEXT
 * set); an 8 KB ROM is seen twice in its page (A13 not wired); 32 KB at
 * 4000h; 48 and 64 KB from 0000h. The rest of the slot reads FFh.
 *
 * Mappers (each a row of a table: the bank's size, which writes select
 * which window's bank, the first banks): ASCII8 (8 KB banks at 4000h,
 * 6000h, 8000h, A000h, chosen by writes to 6000h, 6800h, 7000h, 7800h),
 * ASCII16 (16 KB banks at 4000h and 8000h, by 6000h and 7000h, A11
 * clear), Konami (8 KB banks, 4000h fixed to bank 0, the others by writes
 * to 6000h, 8000h, A000h; 4000h-7FFFh seen again at 0000h, 8000h-BFFFh at
 * C000h), Konami SCC (8 KB banks at 4000h-BFFFh by writes to 5000h, 7000h,
 * 9000h, B000h; with bank 3Fh chosen at 9000h, the SCC's registers at
 * 9800h-9FFFh, scc.h), ASCII16-X (ASCII16's windows, chosen by a write anywhere with
 * A13 set, A12 the window, A8-A11 the bank number's high bits; 8000h-BFFFh
 * seen again at 0000h, 4000h-7FFFh at C000h; its flash not written). A
 * bank number beyond the ROM wraps (its size rounded up to a power of two
 * banks, as the address lines are).
 *
 * The mapper is said by the user or guessed (msx_cart_guess: the ROM's
 * LD (nnnn),A to the registers' addresses counted, as other emulators
 * do); a guess is marked so the front end says it.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_MSX_MSX_CART_H
#define EMU_MSX_MSX_CART_H

#include "core/status.h"
#include "emu/msx/msx_slot.h"
#include "emu/scc/scc.h"

CORE_EXTERN_C_BEGIN

#define MSX_CART_MAX (4u * 1024u * 1024u)   /* the largest ROM taken */

typedef enum MsxMapper {
    MSX_MAPPER_PLAIN,
    MSX_MAPPER_ASCII8,
    MSX_MAPPER_ASCII16,
    MSX_MAPPER_KONAMI,
    MSX_MAPPER_ASCII16X,
    MSX_MAPPER_KONAMI_SCC,
    MSX_MAPPER_COUNT
} MsxMapper;

/* Guess: msx_cart_open finds the mapper. */
#define MSX_MAPPER_GUESS MSX_MAPPER_COUNT

typedef struct MsxCart {
    uint8_t  *memory;        /* 8 KB before the ROM, the ROM padded, 16 KB of FFh */
    uint8_t  *rom;           /* the ROM, padded with FFh to whole banks */
    size_t    size;          /* the file's */
    size_t    padded;        /* the ROM's bytes so padded */
    uint32_t  bank_mask;     /* the banks (a power of two) less one */
    MsxMapper mapper;
    bool      guessed;       /* the mapper was guessed */
    uint8_t   plain_page;    /* plain: the page it starts at */
    uint16_t  bank[4];       /* the bank in each window (mappers) */
    Scc      *scc;           /* Konami SCC: the machine's chip for its slot */
    bool      scc_on;        /* its registers seen at 9800h (bank 3Fh there) */
    bool      opll;          /* MSX-MUSIC: the machine's YM2413 at ports 7Ch-7Dh while it is
                              * in (set by who opens it: C-BIOS's music ROM, D-105) */
    MsxSlot   slot;
} MsxCart;

/* A cartridge of ROM `data`, with `mapper` (MSX_MAPPER_GUESS: guessed).
 * False with why in `error` (empty, too big, too big without a mapper). */
CoreStatus msx_cart_open(MsxCart *cart, const uint8_t *data, size_t size, MsxMapper mapper,
                         CoreError *error);
void       msx_cart_close(MsxCart *cart);

/* The mapper's first banks (power on, reset). */
void msx_cart_reset(MsxCart *cart);

/* The address its header's INIT gives ("AB" at its start), where the BIOS starts it; 0 if
 * none (no header, or a BASIC program's). */
uint16_t msx_cart_init(const MsxCart *cart);

/* The mapper a ROM most likely has: ASCII16-X by its signature ("ASCII16X" at 10h), the
 * others by the writes its code makes. */
MsxMapper msx_cart_guess(const uint8_t *data, size_t size);

/* Names: "plain", "ascii8", "ascii16", "konami", "ascii16x", "konamiscc"; the mapper of a name
 * (case-insensitive), or MSX_MAPPER_COUNT. */
const char *msx_mapper_name(MsxMapper mapper);
MsxMapper   msx_mapper_find(const char *name);

CORE_EXTERN_C_END

#endif /* EMU_MSX_MSX_CART_H */
