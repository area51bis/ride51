/*
 * emu/rp5c01/rp5c01.h - The Ricoh RP5C01 real-time clock, as the MSX2 has it
 * (D-100): ports B4h (the register, 0-15) and B5h (its nibble).
 *
 * Thirteen nibbles a block, four blocks, mode register 13 choosing the
 * block (bits 0-1), the alarm (bit 2, not wired on the MSX) and the timer
 * (bit 3: the clock runs); 14 the test bits (each carry made the time
 * elapsed, as the chip's test mode); 15 the resets (bit 0 the alarm's
 * nibbles, bit 1 the second's fraction). Block 0 is the time (seconds,
 * minutes, hours, the day of the week, the day, the month, the year since
 * 1980, a nibble each digit); block 1 the alarm, 12 or 24 hours (register
 * 10 bit 0: 1 is 24) and the leap year counter (register 11: 0 a leap
 * year); blocks 2 and 3 memory the MSX2's BIOS keeps its settings in.
 * Bits a register lacks are not stored and read 0; reads give the high
 * nibble set; registers 14 and 15 read 0Fh.
 *
 * Time: the chip counts its 16384 Hz in emulated time from a start the
 * front end gives (the host's local time; the core never reads the host's
 * clock, so runs are reproducible). Counters carry as the chip's do, so a
 * value out of range (a date set a digit at a time) is kept until the next
 * carry. The 52 nibbles are what its battery keeps (rp5c01_memory): the
 * time is set again from the host at power on, the rest kept.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_RP5C01_RP5C01_H
#define EMU_RP5C01_RP5C01_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define RP5C01_BLOCKS    4u
#define RP5C01_REGISTERS 13u
#define RP5C01_MEMORY    (RP5C01_BLOCKS * RP5C01_REGISTERS)   /* the nibbles kept */

typedef struct Rp5c01 {
    uint8_t  regs[RP5C01_BLOCKS][RP5C01_REGISTERS];   /* block 0 as last counted */
    uint8_t  mode, test, latch;
    uint64_t hz;            /* master ticks a second */
    uint64_t reference;     /* 16384 Hz ticks at the last update */
    unsigned fraction;      /* of the second, in 16384ths */
    int      seconds, minutes, hours, day_week, days, months, years, leap;   /* days, months
                                                                             * from 0 */
} Rp5c01;

/* The clock at 1980-01-01 00:00, its memory clear; `master_hz` the time's ticks a second. */
void rp5c01_init(Rp5c01 *rtc, uint64_t master_hz);

/* The time `local_seconds` (seconds since 1970, local: core/date) at `now`. */
void rp5c01_set_time(Rp5c01 *rtc, int64_t local_seconds, EmuTime now);

/* The reset line: the timer running, block 0, no test; the time and memory kept. */
void rp5c01_reset(Rp5c01 *rtc, EmuTime now);

/* Port B4h (`port` 0) or B5h (1). */
uint8_t rp5c01_read(Rp5c01 *rtc, unsigned port, EmuTime now);
void    rp5c01_write(Rp5c01 *rtc, unsigned port, uint8_t value, EmuTime now);

/* The nibbles its battery keeps, a byte each (RP5C01_MEMORY), out and back in (the time's
 * block too: rp5c01_set_time sets it afresh). */
void rp5c01_memory(const Rp5c01 *rtc, uint8_t out[RP5C01_MEMORY]);
void rp5c01_set_memory(Rp5c01 *rtc, const uint8_t in[RP5C01_MEMORY]);

CORE_EXTERN_C_END

#endif /* EMU_RP5C01_RP5C01_H */
