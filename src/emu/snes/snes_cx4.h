/*
 * emu/snes/snes_cx4.h - The Cx4's board (20 §9, D-138).
 *
 * Hitachi's HG51B S169 (emu/hg51b) at 20 MHz on the master clock, with its firmware's data
 * ROM (the user's: cx4.rom, §7), on a LoROM board: the CPU reaches its data RAM at
 * 6000h-6BFFh and 7000h-7BFFh and its interface at 6C00h-6FFFh and 7C00h-7FFFh; the chip
 * reads the ROM and the RAM (70h-77h) through the same bus. While the chip has the bus
 * (loading its cache, a DMA, an access) the CPU reads its vectors from the chip's registers
 * and open bus from the rest of the ROM. It runs behind the CPU, caught up when the CPU
 * touches it, at each run's end and every SNES_CX4_CHECK master clocks while it runs; its
 * IRQ when it halts.
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_SNES_SNES_CX4_H
#define EMU_SNES_SNES_CX4_H

#include "emu/common/emu_clock.h"
#include "emu/hg51b/hg51b.h"
#include "emu/snes/snes_cart.h"

CORE_EXTERN_C_BEGIN

#define SNES_CX4_CHECK 256u

extern const SnesFirmware snes_cx4_firmware;

typedef struct SnesCx4 {
    Hg51b    chip;
    EmuClock clock;
    uint64_t base;          /* its clocks at its reset */
    const uint8_t *rom;
    uint32_t rom_size;
    uint8_t *ram;           /* NULL without */
    uint32_t ram_size;
} SnesCx4;

void snes_cx4_init(SnesCx4 *x, const uint8_t *rom, uint32_t rom_size, uint8_t *ram,
                   uint32_t ram_size, const uint8_t *firmware, uint64_t master_hz);
void snes_cx4_reset(SnesCx4 *x, EmuTime now);
void snes_cx4_catch_up(SnesCx4 *x, EmuTime now);

bool snes_cx4_running(const SnesCx4 *x);
bool snes_cx4_busy(const SnesCx4 *x);

/* Its IRQ to the CPU from (EMU_TIME_NEVER: none). */
EmuTime snes_cx4_irq_at(const SnesCx4 *x);

/* The CPU's accesses to 6000h-7FFFh (`offset` the address's low 13 bits). */
uint8_t snes_cx4_read(SnesCx4 *x, unsigned offset, uint8_t bus, EmuTime now);
void    snes_cx4_write(SnesCx4 *x, unsigned offset, uint8_t value, EmuTime now);

/* The CPU's read of the ROM's `offset` while the chip has the bus. */
uint8_t snes_cx4_read_rom(SnesCx4 *x, uint32_t offset, uint8_t bus);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_CX4_H */
