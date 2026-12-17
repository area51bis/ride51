/*
 * emu/snes/snes_superfx.h - The Super FX's boards (20 §9, D-138).
 *
 * The GSU (emu/gsu) on its oscillator (21.44 MHz, a domain of the master
 * clock), sharing the cartridge's ROM and RAM with the 65816: while it runs
 * with the ROM (SCMR's RON) the CPU reads its vectors' table there instead
 * (interrupts go to 0104h-010Eh in the work RAM), with the RAM (RAN) open
 * bus. It runs behind the CPU, caught up when the CPU touches its registers,
 * the ROM while it is lent or the RAM, at each run's end, and while it runs
 * every CHECK master clocks, so a STOP's IRQ reaches the CPU that late at
 * most.
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_SNES_SNES_SUPERFX_H
#define EMU_SNES_SNES_SUPERFX_H

#include "emu/common/emu_clock.h"
#include "emu/gsu/gsu.h"

CORE_EXTERN_C_BEGIN

#define SNES_SUPERFX_HZ    21440000u
#define SNES_SUPERFX_CHECK 256u          /* master clocks between catch-ups while it runs */

typedef struct SnesSuperFx {
    Gsu      gsu;
    EmuClock clock;     /* its oscillator on the master clock */
} SnesSuperFx;

/* The board's ROM and RAM (the cartridge's: the RAM's size a power of two). */
void snes_superfx_init(SnesSuperFx *fx, const uint8_t *rom, uint32_t rom_size, uint8_t *ram,
                       uint32_t ram_size, uint64_t master_hz);

/* /RESET at master time `now`. */
void snes_superfx_reset(SnesSuperFx *fx, EmuTime now);

/* Run up to master time `now`. */
void snes_superfx_catch_up(SnesSuperFx *fx, EmuTime now);

/* Whether it runs (GO), and with the ROM (the CPU's ROM lent), as last caught up. */
bool snes_superfx_running(const SnesSuperFx *fx);
bool snes_superfx_has_rom(const SnesSuperFx *fx);

/* Its IRQ's master time, or EMU_TIME_NEVER. */
EmuTime snes_superfx_irq_at(const SnesSuperFx *fx);

/* The CPU's accesses at `now`: the registers (the address's low 10 bits); the ROM (its
 * address, the offset in the ROM); the RAM (its offset), `bus` when it is lent. */
uint8_t snes_superfx_read(SnesSuperFx *fx, unsigned address, EmuTime now);
void    snes_superfx_write(SnesSuperFx *fx, unsigned address, uint8_t value, EmuTime now);
uint8_t snes_superfx_read_rom(SnesSuperFx *fx, uint32_t address, uint32_t offset, EmuTime now);
uint8_t snes_superfx_read_ram(SnesSuperFx *fx, uint32_t offset, uint8_t bus, EmuTime now);
void    snes_superfx_write_ram(SnesSuperFx *fx, uint32_t offset, uint8_t value, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_SUPERFX_H */
