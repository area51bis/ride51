/*
 * emu/snes/snes_necdsp.h - NEC's DSPs on SNES cartridges (20 §9, D-138).
 *
 * The board around a µPD7725 (DSP-1, 1A, 1B, 2, 3, 4) or a µPD96050
 * (ST010, ST011): its firmware (the user's: Nintendo's and Seta's, §7)
 * chosen by the game's title as bsnes does, its oscillator (7.6 MHz;
 * the ST010's 11, the ST011's 15) a domain of the master clock, one
 * instruction a clock. It runs behind the 65816, caught up to the CPU's
 * time when the CPU touches its ports or its RAM, and at each run's end.
 *
 * Thread-safety: none; it runs on its machine's emulation thread.
 */
#ifndef EMU_SNES_SNES_NECDSP_H
#define EMU_SNES_SNES_NECDSP_H

#include "emu/common/emu_clock.h"
#include "emu/snes/snes_cart.h"
#include "emu/upd7725/upd7725.h"

CORE_EXTERN_C_BEGIN

typedef struct SnesNecDsp {
    Upd7725  chip;
    EmuClock clock;     /* its oscillator on the master clock */
    uint64_t base;      /* the clocks before its reset */
    uint64_t done;      /* the instructions since */
} SnesNecDsp;

/* The firmware a game needs: by its header's title (21 bytes, as they are) and
 * whether it is a µPD96050's board. */
const SnesFirmware *snes_necdsp_firmware(const uint8_t *title, bool upd96050);

/* The chip of `firmware` with its bytes; `ram` the board's battery-backed RAM
 * (the µPD96050's) or NULL for the chip's own. */
void snes_necdsp_init(SnesNecDsp *dsp, const SnesFirmware *firmware, const uint8_t *data,
                      uint8_t *ram, uint64_t master_hz);

/* /RESET at master time `now`. */
void snes_necdsp_reset(SnesNecDsp *dsp, EmuTime now);

/* Run up to master time `now`. */
void snes_necdsp_catch_up(SnesNecDsp *dsp, EmuTime now);

/* The CPU's accesses at `now`: `port` nonzero SR, else DR; the RAM's bytes. */
uint8_t snes_necdsp_read(SnesNecDsp *dsp, unsigned port, EmuTime now);
void    snes_necdsp_write(SnesNecDsp *dsp, unsigned port, uint8_t value, EmuTime now);
uint8_t snes_necdsp_read_ram(SnesNecDsp *dsp, unsigned offset, EmuTime now);
void    snes_necdsp_write_ram(SnesNecDsp *dsp, unsigned offset, uint8_t value, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_SNES_SNES_NECDSP_H */
