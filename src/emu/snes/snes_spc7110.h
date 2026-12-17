/*
 * emu/snes/snes_spc7110.h - The SPC7110's boards (20 §9, D-138).
 *
 * As ares has it: the program ROM (the first MB) at 00h-0Fh, 80h-8Fh 8000h-FFFFh and C0h-CFh;
 * the data ROM (the rest) in 1 MB banks at D0h-FFh (4831h-4833h; 4834h its size and D0h-DFh
 * the program's); the RAM at 6000h-7FFFh while 4830h enables it; the decompression unit
 * (4800h-480Ch, and 50h's bank: a tile's bytes at 1, 2 or 4 bits a pixel, by neviksti's
 * and talarubi's arithmetic decoder), the data port (4810h-481Ah: the data ROM read with its
 * offset, adjust and stride) and the arithmetic unit (4820h-482Fh: 16 x 16 multiply, 32 / 16
 * divide, signed or not). The units' work takes its time (20, 30, 40 clocks of the master's
 * 21.48 MHz): its status busy meanwhile. The fan translation's board with 7 MB (an
 * expansion ROM at 40h-4Fh) too.
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_SNES_SNES_SPC7110_H
#define EMU_SNES_SNES_SPC7110_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define SNES_SPC7110_PROGRAM 0x100000u

/* The decoder (as ares's): its model's contexts, its arithmetic range and input. */
typedef struct SnesSpc7110Decoder {
    uint8_t  prediction[5][15], swap[5][15];
    unsigned bpp;
    uint32_t offset;
    unsigned bits;
    uint16_t range, input;
    uint8_t  output;
    uint64_t pixels, colormap;
    uint32_t result;
} SnesSpc7110Decoder;

typedef struct SnesSpc7110 {
    const uint8_t *program, *data;
    uint32_t program_size, data_size;
    uint8_t *ram;
    uint32_t ram_size;
    uint8_t  r[0x40];            /* 4800h-483Fh as written (the units' state besides) */
    uint8_t  dcu_mode;
    uint32_t dcu_address;
    unsigned dcu_offset;
    uint8_t  tile[32];
    EmuTime  dcu_at, mul_at, div_at;   /* the units' work done at (EMU_TIME_NEVER: none) */
    SnesSpc7110Decoder decoder;
    bool     map_changed;        /* 4830h-4834h written: the CPU's pages to follow */
} SnesSpc7110;

/* `rom` the cartridge's (the program's MB, then the data's `data_size` bytes). */
void snes_spc7110_init(SnesSpc7110 *s, const uint8_t *rom, uint32_t data_size, uint8_t *ram,
                       uint32_t ram_size);
void snes_spc7110_reset(SnesSpc7110 *s);

/* The registers 4800h-483Fh (`reg` the low 6 bits) at `now`. */
uint8_t snes_spc7110_read(SnesSpc7110 *s, unsigned reg, uint8_t bus, EmuTime now);
void    snes_spc7110_write(SnesSpc7110 *s, unsigned reg, uint8_t value, EmuTime now);

/* The RAM at 6000h-7FFFh by its offset (0 and nothing written while 4830h disables it). */
uint8_t snes_spc7110_read_ram(const SnesSpc7110 *s, uint32_t offset);
void    snes_spc7110_write_ram(SnesSpc7110 *s, uint32_t offset, uint8_t value);

/* The ROM at `address` (00h-3Fh, 80h-BFh 8000h-FFFFh; C0h-FFh): its 4 KB page's bytes, or
 * NULL where it reads 0 (beyond the data ROM's size by 4834h). */
const uint8_t *snes_spc7110_rom_page(const SnesSpc7110 *s, uint32_t address);
uint8_t snes_spc7110_read_rom(const SnesSpc7110 *s, uint32_t address);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_SPC7110_H */
