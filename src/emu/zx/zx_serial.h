/*
 * emu/zx/zx_serial.h - The 128K's RS232/MIDI socket and a device on it
 * (06 §1): what the AY's I/O port A drives and reads.
 *
 * The 128K wires port A (register 14) to its two serial sockets; the ROM
 * makes the signals by program (LPRINT and LLIST at 9600 baud by default,
 * PLAY's MIDI at 31250, INKEY$ #3 reading). As the AY reads them (the
 * connector's drivers invert): bit 2 CTS out (0: the Spectrum can take a
 * byte), bit 3 the data out (1: mark), bit 6 DTR in (0: the device can
 * take a byte), bit 7 the data in (1: mark). Bits 0, 1, 4 and 5 are the
 * keypad's socket, with nothing on it (they read 1, the 128K's ROM then
 * finds no keypad).
 *
 * The device is a serial terminal at one speed, 8 data bits, no parity:
 * - what the Spectrum sends (bit 3) is read as a UART does, each bit
 *   sampled in its middle from the start bit's edge, each byte given to
 *   the device's function as its stop bit is seen; the line is known only
 *   at the writes that change it, so the samples between two writes are
 *   taken at the second (and at zx_serial_flush, each frame);
 * - what it sends (zx_serial_send) goes out one byte at a time while the
 *   Spectrum's CTS says it can take one, the next right after the stop
 *   bit while it still does; the line's level is computed when it is read
 *   (nothing per T-state, no events);
 * - its DTR always says ready.
 * With no device attached the inputs read 1 (DTR busy: LPRINT waits for
 * a printer, as on a real 128K with nothing plugged in).
 *
 * Times are master times (the machine's T-states). Thread-safety: none;
 * on the machine's thread.
 */
#ifndef EMU_ZX_ZX_SERIAL_H
#define EMU_ZX_ZX_SERIAL_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

/* Port A's bits (register 14). */
#define ZX_SERIAL_CTS   0x04u   /* out: 0 = the Spectrum can take a byte */
#define ZX_SERIAL_TXD   0x08u   /* out: the Spectrum's data, 1 = mark */
#define ZX_SERIAL_DTR   0x40u   /* in: 0 = the device can take a byte */
#define ZX_SERIAL_RXD   0x80u   /* in: the device's data, 1 = mark */

#define ZX_SERIAL_DEFAULT_BAUD 9600u
#define ZX_SERIAL_MIDI_BAUD    31250u

/* A byte the Spectrum sent, as the device reads it. */
typedef void (*ZxSerialByteFn)(void *user, uint8_t byte);

typedef struct ZxSerial {
    bool      attached;
    uint32_t  baud;
    uint64_t  master_hz;
    /* from the Spectrum */
    bool      line;            /* its data line now (true: mark) */
    EmuTime   rx_start;        /* the start bit's edge, EMU_TIME_NEVER between bytes */
    unsigned  rx_bit;          /* the next bit to sample: 0-7 data, 8 the stop bit */
    uint8_t   rx_byte;
    ZxSerialByteFn received;   /* NULL: the bytes are dropped */
    void     *user;
    uint32_t  framing_errors;  /* bytes whose stop bit was a space (dropped) */
    /* to the Spectrum */
    bool      cts;             /* the Spectrum can take a byte */
    uint8_t  *in;              /* bytes to send: in[in_next..in_size) */
    size_t    in_size, in_next, in_capacity;
    EmuTime   tx_start;        /* the start bit of the byte going out, or NEVER */
} ZxSerial;

void zx_serial_init(ZxSerial *s, uint64_t master_hz);
void zx_serial_fini(ZxSerial *s);

/* A device at `baud` on the socket, the Spectrum's bytes to `received`;
 * or none (bytes waiting to be sent are dropped). */
void zx_serial_attach(ZxSerial *s, bool attached, uint32_t baud, ZxSerialByteFn received,
                      void *user);

/* Port A as the AY drives it (FFh while it is an input) from `when`. */
void zx_serial_pins_out(ZxSerial *s, EmuTime when, uint8_t pins);

/* Port A as the socket drives it at `when` (1 where nothing pulls it). */
uint8_t zx_serial_pins_in(ZxSerial *s, EmuTime when);

/* The line up to `when` (each frame), so a byte whose last write came
 * before it is complete. */
void zx_serial_flush(ZxSerial *s, EmuTime when);

/* Bytes for the device to send, after those it has (from `now`). */
void zx_serial_send(ZxSerial *s, EmuTime now, const uint8_t *bytes, size_t size);

/* Bytes still to send (the one going out included). */
size_t zx_serial_pending(const ZxSerial *s);

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_SERIAL_H */
