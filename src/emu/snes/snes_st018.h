/*
 * emu/snes/snes_st018.h - The ST018's board (20 §9, D-138).
 *
 * Seta's ST018: an ARM60 (emu/arm) at 21.44 MHz with its firmware (the user's: st018.rom,
 * the program's 128 KB then the data ROM's 32 KB, §7) and 16 KB of RAM, talking to the CPU
 * through a byte each way at 3800h-38FFh (3800h the ARM's byte, 3802h the CPU's and the
 * signal's clear, 3804h the status and the reset). As ares has it: after its reset it is
 * ready 65,536 clocks later; it runs behind the CPU, caught up when the CPU touches it.
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_SNES_SNES_ST018_H
#define EMU_SNES_SNES_ST018_H

#include "emu/arm/arm.h"
#include "emu/common/emu_clock.h"
#include "emu/snes/snes_cart.h"

CORE_EXTERN_C_BEGIN

#define SNES_ST018_PROGRAM 0x20000u
#define SNES_ST018_DATA    0x8000u
#define SNES_ST018_RAM     0x4000u

extern const SnesFirmware snes_st018_firmware;

typedef struct SnesSt018Byte {
    bool    ready;
    uint8_t data;
} SnesSt018Byte;

typedef struct SnesSt018 {
    Arm      arm;
    EmuClock clock;
    uint64_t base;           /* its clocks at the machine's reset */
    uint64_t ready_at;       /* its clock when it is ready after its reset */
    uint8_t  ram[SNES_ST018_RAM];
    SnesSt018Byte to_arm, to_cpu;
    bool     reset;          /* held by 3804h's bit 0 */
    bool     ready, signal;
} SnesSt018;

/* `firmware` the owner's (the program's 128 KB, the data ROM's 32 KB), read only. */
void snes_st018_init(SnesSt018 *s, uint8_t *firmware, uint64_t master_hz);
void snes_st018_reset(SnesSt018 *s, EmuTime now);
void snes_st018_catch_up(SnesSt018 *s, EmuTime now);

/* The CPU's accesses to 3800h-38FFh (`offset` the address's low 8 bits). */
uint8_t snes_st018_read(SnesSt018 *s, unsigned offset, EmuTime now);
void    snes_st018_write(SnesSt018 *s, unsigned offset, uint8_t value, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_ST018_H */
