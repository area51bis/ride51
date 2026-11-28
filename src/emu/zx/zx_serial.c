/*
 * emu/zx/zx_serial.c - The 128K's RS232/MIDI socket (see zx_serial.h).
 */
#include "emu/zx/zx_serial.h"

#include "core/alloc.h"

#include <string.h>

#define FRAME_BITS 10u   /* start, 8 data, stop */
#define STOP_BIT   8u    /* rx_bit of the stop bit */

/* Master time `bits` bits after a start (exact: no drift over a byte). */
static EmuTime bits_time(const ZxSerial *s, uint64_t bits)
{
    return emu_muldiv(bits, s->master_hz, s->baud, false);
}

/* The middle of bit `n` after the start bit (0: the first data bit). */
static EmuTime sample_time(const ZxSerial *s, unsigned n)
{
    return emu_muldiv(2u * n + 3u, s->master_hz, 2u * (uint64_t)s->baud, false);
}

/* ---- From the Spectrum --------------------------------------------------------- */

/* Samples the line, as it is now, at every sample time before `until`. */
static void rx_advance(ZxSerial *s, EmuTime until)
{
    while (s->rx_start != EMU_TIME_NEVER && s->rx_start + sample_time(s, s->rx_bit) < until) {
        if (s->rx_bit < STOP_BIT) {
            s->rx_byte = (uint8_t)(s->rx_byte | ((unsigned)s->line << s->rx_bit));
            s->rx_bit++;
            continue;
        }
        if (!s->line) {
            s->framing_errors++;
        } else if (s->received != NULL) {
            s->received(s->user, s->rx_byte);
        }
        s->rx_start = EMU_TIME_NEVER;
    }
}

/* ---- To the Spectrum ------------------------------------------------------------ */

static size_t pending(const ZxSerial *s)
{
    return s->in_size - s->in_next;
}

/* Ends the bytes whose stop bit is over by `until`; the next follows at
 * once while the Spectrum can take it. */
static void tx_advance(ZxSerial *s, EmuTime until)
{
    while (s->tx_start != EMU_TIME_NEVER) {
        EmuTime end = s->tx_start + bits_time(s, FRAME_BITS);
        if (end > until) {
            return;
        }
        s->in_next++;
        if (s->in_next == s->in_size) {
            s->in_next = s->in_size = 0;
        }
        s->tx_start = s->cts && pending(s) > 0 ? end : EMU_TIME_NEVER;
    }
}

/* The device answers the Spectrum's CTS a bit's time after it sees it. */
static void tx_begin(ZxSerial *s, EmuTime when)
{
    if (s->attached && s->cts && s->tx_start == EMU_TIME_NEVER && pending(s) > 0) {
        s->tx_start = when + bits_time(s, 1);
    }
}

/* The device's data line at `when` (true: mark). */
static bool tx_line(const ZxSerial *s, EmuTime when)
{
    uint64_t bit;
    if (s->tx_start == EMU_TIME_NEVER || when < s->tx_start) {
        return true;
    }
    bit = emu_muldiv(when - s->tx_start, s->baud, s->master_hz, false);
    if (bit == 0) {
        return false;                                   /* the start bit */
    }
    return bit > STOP_BIT || ((s->in[s->in_next] >> (bit - 1u)) & 1u) != 0;
}

/* ---- API ---------------------------------------------------------------------------- */

void zx_serial_init(ZxSerial *s, uint64_t master_hz)
{
    memset(s, 0, sizeof *s);
    s->master_hz = master_hz;
    s->baud = ZX_SERIAL_DEFAULT_BAUD;
    s->line = true;
    s->rx_start = EMU_TIME_NEVER;
    s->tx_start = EMU_TIME_NEVER;
}

void zx_serial_fini(ZxSerial *s)
{
    core_free(s->in);
    memset(s, 0, sizeof *s);
}

void zx_serial_attach(ZxSerial *s, bool attached, uint32_t baud, ZxSerialByteFn received,
                      void *user)
{
    s->attached = attached;
    s->received = received;
    s->user = user;
    s->baud = baud != 0 ? baud : ZX_SERIAL_DEFAULT_BAUD;
    s->rx_start = EMU_TIME_NEVER;                       /* a byte under way is lost */
    s->tx_start = EMU_TIME_NEVER;
    if (!attached) {
        s->in_size = s->in_next = 0;
    }
}

void zx_serial_pins_out(ZxSerial *s, EmuTime when, uint8_t pins)
{
    bool line = (pins & ZX_SERIAL_TXD) != 0, cts = (pins & ZX_SERIAL_CTS) == 0;
    if (!s->attached) {
        s->line = line;
        s->cts = cts;
        return;
    }
    rx_advance(s, when);
    tx_advance(s, when);
    if (s->rx_start == EMU_TIME_NEVER && s->line && !line) {
        s->rx_start = when;                             /* a start bit */
        s->rx_bit = 0;
        s->rx_byte = 0;
    }
    s->line = line;
    if (cts != s->cts) {
        s->cts = cts;
        tx_begin(s, when);
    }
}

uint8_t zx_serial_pins_in(ZxSerial *s, EmuTime when)
{
    uint8_t pins = 0xFF;
    if (!s->attached) {
        return pins;
    }
    tx_advance(s, when);
    pins &= (uint8_t)~ZX_SERIAL_DTR;
    if (!tx_line(s, when)) {
        pins &= (uint8_t)~ZX_SERIAL_RXD;
    }
    return pins;
}

void zx_serial_flush(ZxSerial *s, EmuTime when)
{
    if (s->attached) {
        rx_advance(s, when);
        tx_advance(s, when);
    }
}

void zx_serial_send(ZxSerial *s, EmuTime now, const uint8_t *bytes, size_t size)
{
    if (!s->attached || size == 0) {
        return;
    }
    tx_advance(s, now);
    if (s->in_size + size > s->in_capacity) {
        while (s->in_size + size > s->in_capacity) {
            s->in_capacity = s->in_capacity ? s->in_capacity * 2u : 256u;
        }
        s->in = (uint8_t *)core_realloc(s->in, s->in_capacity);
    }
    memcpy(s->in + s->in_size, bytes, size);
    s->in_size += size;
    tx_begin(s, now);
}

size_t zx_serial_pending(const ZxSerial *s)
{
    return pending(s);
}
