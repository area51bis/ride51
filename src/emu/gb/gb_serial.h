/*
 * emu/gb/gb_serial.h - The Game Boy's serial port: SB and SC (23 §2, D-147).
 *
 * A transfer with the internal clock (SC 81h) shifts SB's eight bits out
 * on the system counter's bit 8 falling (8192 Hz), and in what the link
 * gives: no link (D-147), so 1s; done, SC's bit 7 clears and the serial
 * interrupt comes. The Color's SC bit 1 shifts on bit 3 (262 144 Hz; its
 * double speed doubles both). With the external clock nothing shifts. The byte sent
 * is told as the transfer starts (a debugger's console, the test
 * programs' reports).
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_GB_GB_SERIAL_H
#define EMU_GB_GB_SERIAL_H

#include "emu/gb/gb_timer.h"

CORE_EXTERN_C_BEGIN

typedef struct GbSerial {
    uint8_t  sb, sc;
    bool     color;         /* the Color's fast clock there (SC bit 1) */
    EmuTime  done_at;       /* the transfer's end and interrupt (EMU_TIME_NEVER) */
    void   (*sent)(void *user, uint8_t byte);   /* NULL: none told */
    void    *user;
} GbSerial;

/* Power on: SB 00h, SC's bits clear, no transfer. */
void gb_serial_power_on(GbSerial *serial);

/* The Color's fast clock there (in its own mode) or not. */
void gb_serial_set_fast(GbSerial *serial, bool fast);

/* FF01h (0) and FF02h (1) at `now`, the clock from `timer`. */
uint8_t gb_serial_read(GbSerial *serial, unsigned reg, EmuTime now);
void    gb_serial_write(GbSerial *serial, const GbTimer *timer, unsigned reg, uint8_t value,
                        EmuTime now);

/* The running transfer's end (its interrupt) after `now`, or EMU_TIME_NEVER. */
EmuTime gb_serial_irq_at(GbSerial *serial, EmuTime now);

/* DIV written at `now` (the timer's write made here): the counter cleared, its clock's
 * bit may fall, and the bits left shift from the counter's new count. */
void gb_serial_write_div(GbSerial *serial, GbTimer *timer, uint8_t value, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_GB_GB_SERIAL_H */
