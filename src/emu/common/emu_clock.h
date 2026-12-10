/*
 * emu/common/emu_clock.h - Emulated time and clock domains (07 §3, 06).
 *
 * A machine has one master timeline: EmuTime counts ticks of its master
 * clock (the PC uses its CPU clock, so the CPU runs without conversions).
 * Every other clock (the PIT's 1.193182 MHz, a VGA dot clock, ...) is a
 * domain whose frequency is an exact fraction; conversions are computed
 * from absolute times with exact integer arithmetic, so nothing drifts
 * however long the machine runs.
 */
#ifndef EMU_COMMON_EMU_CLOCK_H
#define EMU_COMMON_EMU_CLOCK_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

typedef uint64_t EmuTime;

#define EMU_TIME_NEVER CORE_UINT64_MAX   /* C++98 too: no LL suffix */

/* a * b / c with a 128-bit product, rounded down or up. c must not be 0;
 * a result above 64 bits saturates to UINT64_MAX. */
uint64_t emu_muldiv(uint64_t a, uint64_t b, uint64_t c, bool round_up);

/* A clock domain: `num` domain ticks every `den` master ticks. */
typedef struct EmuClock {
    uint64_t num;
    uint64_t den;
} EmuClock;

/* A domain of hz_num / hz_den Hz on a master clock of master_hz Hz. */
void emu_clock_init(EmuClock *clock, uint64_t hz_num, uint64_t hz_den, uint64_t master_hz);

/* Domain ticks completed at master time `t` (rounded down). */
uint64_t emu_clock_ticks(const EmuClock *clock, EmuTime t);

/* The first master time at which `ticks` domain ticks have completed. */
EmuTime emu_clock_time(const EmuClock *clock, uint64_t ticks);

CORE_EXTERN_C_END

#endif /* EMU_COMMON_EMU_CLOCK_H */
