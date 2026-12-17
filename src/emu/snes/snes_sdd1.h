/*
 * emu/snes/snes_sdd1.h - The S-DD1's board (20 §9, D-138).
 *
 * Its registers at 4800h-4807h: the DMA channels it may decompress for (4800h, and 4801h
 * each transfer's), the ROM's four 1 MB windows at C0h-FFh (4804h-4807h; bit 7 of 4805h
 * and 4807h putting 20h-3Fh and A0h-BFh over 00h-1Fh's); and its decompressor, which gives
 * the bytes of a DMA from C0h-FFh at the channel's address instead of the ROM's (as ares:
 * the input manager, the Golomb-code decoder, the eight bit generators, the probability
 * estimation, the context model, the output logic).
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_SNES_SNES_SDD1_H
#define EMU_SNES_SNES_SDD1_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

/* The decompressor: from `offset` of the ROM through the windows. */
typedef struct SnesSdd1Decoder {
    uint32_t offset;
    unsigned bits;             /* the input's bit count */
    uint8_t  mps[8];           /* each bit generator's run of the most probable */
    bool     lps[8];           /* and its less probable bit after */
    uint8_t  status[32], sense[32];   /* each context's state and most probable bit */
    uint8_t  planes, context_bits, bit_number, plane;
    uint16_t previous[8];      /* each bitplane's last bits */
    uint8_t  r0, r1, r2;
} SnesSdd1Decoder;

typedef struct SnesSdd1 {
    const uint8_t *rom;
    uint32_t rom_size;
    uint8_t  enable, transfer;     /* 4800h, 4801h */
    uint8_t  bank[4];              /* 4804h-4807h */
    bool     streaming;            /* the decompressor started on this transfer */
    uint32_t left;                 /* its bytes left */
    SnesSdd1Decoder decoder;
} SnesSdd1;

void snes_sdd1_init(SnesSdd1 *s, const uint8_t *rom, uint32_t rom_size);
void snes_sdd1_reset(SnesSdd1 *s);

/* 4800h-480Fh by the address's low 4 bits; the holes read the ROM's bytes there. */
uint8_t snes_sdd1_read_register(const SnesSdd1 *s, unsigned reg);
void    snes_sdd1_write_register(SnesSdd1 *s, unsigned reg, uint8_t value);

/* The ROM's offset of `address` (00h-3Fh, 80h-BFh 8000h-FFFFh; C0h-FFh) through the windows. */
uint32_t snes_sdd1_rom_offset(const SnesSdd1 *s, uint32_t address);

/* Whether a transfer may be decompressed (4800h and 4801h share a channel). */
bool snes_sdd1_armed(const SnesSdd1 *s);

/* A read of C0h-FFh: the decompressor's next byte when `channel` (0-7, or -1: none) is
 * enabled in both registers and its DMA reads `address` (`count` its bytes, 0: 65536), the
 * ROM's otherwise. Its transfer done, 4801h's bit is cleared. */
uint8_t snes_sdd1_read(SnesSdd1 *s, uint32_t address, int channel, unsigned count);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_SDD1_H */
