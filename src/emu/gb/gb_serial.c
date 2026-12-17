/*
 * emu/gb/gb_serial.c - The serial port (see gb_serial.h).
 */
#include "emu/gb/gb_serial.h"

#define SC_START    0x80u
#define SC_INTERNAL 0x01u
#define SC_FAST     0x02u     /* the Color's */
#define CLOCK_BIT   8u        /* 8192 Hz: a bit each 512 counts */
#define FAST_BIT    3u        /* 262 144 Hz */

static unsigned clock_bit(const GbSerial *s)
{
    return s->sc & SC_FAST ? FAST_BIT : CLOCK_BIT;
}
#define BITS        8u

static void sync(GbSerial *s, EmuTime now)
{
    if (s->done_at <= now) {
        s->sb = 0xFF;                       /* the link's 1s shifted in */
        s->sc &= (uint8_t)~SC_START;
        s->done_at = EMU_TIME_NEVER;
    }
}

/* The transfer's end: the eighth fall of the clock's bit after `now`. */
static void schedule(GbSerial *s, const GbTimer *timer, EmuTime now, unsigned bits)
{
    s->done_at = gb_timer_fall(timer, now, clock_bit(s), bits);
}

void gb_serial_set_fast(GbSerial *s, bool fast)
{
    s->color = fast;
    if (!fast) {
        s->sc &= (uint8_t)~SC_FAST;
    }
}

void gb_serial_power_on(GbSerial *s)
{
    s->color = false;
    s->sb = 0;
    s->sc = 0;
    s->done_at = EMU_TIME_NEVER;
}

uint8_t gb_serial_read(GbSerial *s, unsigned reg, EmuTime now)
{
    sync(s, now);
    return reg == 0 ? s->sb : (uint8_t)((s->color ? 0x7Cu : 0x7Eu) | s->sc);
}

void gb_serial_write(GbSerial *s, const GbTimer *timer, unsigned reg, uint8_t value,
                     EmuTime now)
{
    sync(s, now);
    if (reg == 0) {
        s->sb = value;
        return;
    }
    s->sc = (uint8_t)(value & (SC_START | SC_INTERNAL | (s->color ? SC_FAST : 0u)));
    if ((s->sc & (SC_START | SC_INTERNAL)) == (SC_START | SC_INTERNAL)) {
        schedule(s, timer, now, BITS);
        if (s->sent != NULL) {
            s->sent(s->user, s->sb);
        }
    } else {
        s->done_at = EMU_TIME_NEVER;
    }
}

EmuTime gb_serial_irq_at(GbSerial *s, EmuTime now)
{
    sync(s, now);
    return s->done_at;
}

void gb_serial_write_div(GbSerial *s, GbTimer *timer, uint8_t value, EmuTime now)
{
    unsigned bit = clock_bit(s);
    uint64_t period = (uint64_t)2u << bit, counts;
    unsigned left = 0;
    sync(s, now);
    if (s->done_at != EMU_TIME_NEVER) {
        counts = gb_timer_counter(timer, now);
        left = (unsigned)(gb_timer_counter(timer, s->done_at) / period - counts / period);
        if (counts >> bit & 1u) {
            left--;                         /* the clearing is a fall: a bit shifts */
        }
    }
    gb_timer_write(timer, 0, value, now);
    if (s->done_at != EMU_TIME_NEVER) {
        if (left == 0) {
            s->done_at = now;
            sync(s, now);
        } else {
            schedule(s, timer, now, left);
        }
    }
}
