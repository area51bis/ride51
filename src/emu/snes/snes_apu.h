/*
 * emu/snes/snes_apu.h - The SNES's APU: the S-SMP (an SPC700, emu/spc700)
 * and the S-DSP (emu/sdsp) on their 64 KB of RAM (20 §3, §6; D-138).
 *
 * The board: the S-SMP's registers at 00F0h-00FFh (TEST's wait states,
 * CONTROL, the DSP's address and data, the four ports each way, the
 * three timers), its IPL ROM over FFC0h-FFFFh (RIDE51's own, snes_ipl.s, or
 * Nintendo's from the user, §7),
 * the DSP stepping once an SPC700 cycle, its samples into the machine's
 * sound.
 *
 * Its clock is the APU's resonator (24.576 MHz nominal; the SPC700's
 * cycle 2 of its 2.048 MHz clocks, the DSP's sample 64): a domain of the
 * machine's master clock (EmuClock). It runs behind the CPU, caught up to
 * the CPU's time when the CPU touches a port (2140h-217Fh) and at the end
 * of each run; the DSP is caught up to the SPC700 at each sample and when
 * the SPC700 touches its registers, so each sees the other's RAM within
 * a sample. Everything depends only on emulated time.
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_SNES_SNES_APU_H
#define EMU_SNES_SNES_APU_H

#include "emu/common/emu_clock.h"
#include "emu/common/emu_sound.h"
#include "emu/sdsp/sdsp.h"
#include "emu/spc700/spc700.h"

CORE_EXTERN_C_BEGIN

#define SNES_APU_HZ      2048000u   /* its clocks: the resonator's 24.576 MHz / 12 */
#define SNES_APU_IPL_SIZE 64u

/* Nintendo's IPL ROM's good dumps' SHA-1s (app_rom_find's list). */
extern const char snes_apu_ipl_sha1s[];
/* RIDE51's own IPL ROM (snes_ipl.s, D-145): Nintendo's boot protocol and timing. */
extern const uint8_t snes_apu_ipl_own[SNES_APU_IPL_SIZE];

typedef struct SnesApuTimer {
    unsigned period;     /* clocks between its input's falls: 256 (8 kHz) or 32 (64 kHz) */
    unsigned target;     /* 0: 256 */
    unsigned stage2;     /* counts up to target */
    unsigned stage3;     /* the 4-bit output, read and cleared at FDh-FFh */
    bool     enable;
} SnesApuTimer;

typedef struct SnesApu {
    Spc700       smp;
    Sdsp         dsp;
    EmuClock     clock;       /* SNES_APU_HZ on the master clock */
    uint64_t     base;        /* the clocks before the SPC700's t 0 */
    uint64_t     dsp_at;      /* the clock the DSP has reached */
    uint64_t     timers_at;   /* the clock the timers have reached */
    uint8_t      ipl[SNES_APU_IPL_SIZE];
    bool         ipl_on;      /* CONTROL bit 7 */
    /* TEST */
    bool         timers_disable, ram_writable, ram_disable, timers_enable;
    unsigned     external_ws, internal_ws;
    unsigned     dsp_address;
    uint8_t      from_cpu[4]; /* the CPU's writes, read at 00F4h-00F7h */
    uint8_t      to_cpu[4];   /* the SPC700's, read at 2140h-2143h */
    uint8_t      aux[2];      /* 00F8h-00F9h */
    SnesApuTimer timer[3];
    /* The sound: the DSP's sample held from `mixed` (clocks * 3: 1/128 of a 48 kHz frame). */
    EmuSound    *sound;
    int16_t      level[2];
    uint64_t     mixed;
    uint8_t      ram[0x10000];
} SnesApu;

/* Powered on: the RAM cleared, RIDE51's own IPL ROM (snes_apu_set_ipl another), the
 * sound's source added to `sound`. `master_hz` the machine's clock. */
void snes_apu_init(SnesApu *apu, EmuSound *sound, uint64_t master_hz);

/* Another IPL ROM's 64 bytes (Nintendo's, the user's). */
void snes_apu_set_ipl(SnesApu *apu, const uint8_t ipl[SNES_APU_IPL_SIZE]);

/* Power on at master time `now`: the RAM and the DSP's registers cleared, then a reset. */
void snes_apu_power_on(SnesApu *apu, EmuTime now);

/* /RESET at `now` (the console's reset button resets the APU too). */
void snes_apu_reset(SnesApu *apu, EmuTime now);

/* Runs the APU up to master time `now`. */
void snes_apu_catch_up(SnesApu *apu, EmuTime now);

/* The CPU's side of the ports (2140h-2143h, mirrored to 217Fh) at `now`. */
uint8_t snes_apu_port_read(SnesApu *apu, unsigned port, EmuTime now);
void    snes_apu_port_write(SnesApu *apu, unsigned port, uint8_t value, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_APU_H */
