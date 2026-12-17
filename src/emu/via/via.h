/*
 * emu/via/via.h - The MOS 6522 VIA, as the 1541 has two of them (19 §8b, D-137).
 *
 * Sixteen registers: port B and A (0, 1; 15 is port A without the
 * handshake), their directions (2, 3), timer 1's counter (4, 5) and latch
 * (6, 7), timer 2's counter (8, 9), the shift register (10), the auxiliary
 * control register (11: the ports' latching, the shift register's mode,
 * timer 2's and timer 1's), the peripheral control register (12: CA1, CA2,
 * CB1, CB2), the interrupt flags (13) and their enable (14).
 *
 * Time: the chip counts φ2 cycles, `now` the cycle of an access (EmuTime
 * as its CPU's cycles). It runs lazily: the timers are counted from the
 * time elapsed, an access first setting the flags of the time-outs before
 * it.
 *
 * Timer 1: written at cycle w (its counter's high byte), it holds the latch
 * at w + 1 and counts down each cycle; past 0 it reads FFFFh (the time-out:
 * its flag set), then the latch again, so it times out every latch + 2
 * cycles. One-shot (ACR bit 6 clear) sets its flag at the first time-out
 * only; free-running at each. PB7 is its output when ACR bit 7 says: low
 * from the write, high at the time-out (one-shot) or toggled at each.
 * Reading its counter's low byte, or writing its latch's high byte, clears
 * its flag.
 *
 * Timer 2: one-shot (ACR bit 5 clear): written at w, the latch at w + 1,
 * counting down; its flag at the first time-out (FFFFh), counting on from
 * there. Counting PB6's falls (bit 5 set): its flag when it reaches 0.
 * Reading its counter's low byte clears its flag.
 *
 * The control lines: CA1 and CB1 inputs set their flags on the edge PCR
 * chooses (and latch the port's input when ACR says). CA2 and CB2 are
 * inputs (an edge sets the flag; the port's access clears it, except in
 * the independent modes) or outputs: handshake (low after the port's
 * access, CB2 after a write only; high at CA1's or CB1's edge), a one-cycle
 * pulse, or held low or high. ViaBus.control says when an output changes.
 *
 * Interrupts: /IRQ is low while a flag and its enable are both set;
 * writing the flags clears those written 1, writing the enable sets (bit 7
 * set) or clears the bits given. The machine learns when /IRQ will fall
 * with via_irq_at.
 *
 * Ports: the outputs are a register's bits where its direction is 1, high
 * where it is 0 (via_port_out); reading port A gives the pins' levels, port
 * B its output register where it drives and the pins elsewhere (the
 * machine's, ViaBus.in).
 *
 * Pending: the shift register shifts nothing yet (no line of the 1541's
 * uses it); written and read, its flag set by no shift.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_VIA_VIA_H
#define EMU_VIA_VIA_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define VIA_REGISTERS 16u

/* The registers. */
#define VIA_ORB   0x0u
#define VIA_ORA   0x1u
#define VIA_DDRB  0x2u
#define VIA_DDRA  0x3u
#define VIA_T1CL  0x4u
#define VIA_T1CH  0x5u
#define VIA_T1LL  0x6u
#define VIA_T1LH  0x7u
#define VIA_T2CL  0x8u
#define VIA_T2CH  0x9u
#define VIA_SR    0xAu
#define VIA_ACR   0xBu
#define VIA_PCR   0xCu
#define VIA_IFR   0xDu
#define VIA_IER   0xEu
#define VIA_ORA_NH 0xFu

/* The interrupt flags. */
#define VIA_INT_CA2 0x01u
#define VIA_INT_CA1 0x02u
#define VIA_INT_SR  0x04u
#define VIA_INT_CB2 0x08u
#define VIA_INT_CB1 0x10u
#define VIA_INT_T2  0x20u
#define VIA_INT_T1  0x40u
#define VIA_INT_IRQ 0x80u   /* read: /IRQ low; IER written: set (else clear) */

/* The control lines (ViaBus.control, via_set_line). */
enum { VIA_CA1, VIA_CA2, VIA_CB1, VIA_CB2 };

typedef struct ViaBus {
    void *user;
    /* Port `port`'s (0 A, 1 B) pins as the machine has them, given what the chip drives
     * (`driven`: via_port_out's); a bit 1 where nothing pulls it low. NULL: all high. */
    uint8_t (*in)(void *user, unsigned port, uint8_t driven);
    /* Port `port`'s outputs changed. May be NULL. */
    void (*out)(void *user, unsigned port, uint8_t driven);
    /* CA2's or CB2's output (VIA_CA2, VIA_CB2) changed to `high`. May be NULL. */
    void (*control)(void *user, unsigned line, bool high);
} ViaBus;

typedef struct Via {
    ViaBus   bus;
    EmuTime  now;            /* the time-outs before it have been counted */
    uint8_t  or_[2], ddr[2]; /* A, B */
    uint8_t  latched[2];     /* the inputs latched at CA1's, CB1's edge */
    uint8_t  sr, acr, pcr, ifr, ier;
    uint16_t t1_latch, t2_latch;
    EmuTime  t1_next;        /* timer 1's next time-out (it reads FFFFh there) */
    EmuTime  t1_last;        /* its last one (EMU_TIME_NEVER: none since written) */
    bool     t1_armed;       /* its flag set at the next time-out */
    bool     pb7;            /* its output on PB7 */
    EmuTime  t2_next;        /* timer 2's time-out, one-shot (it counts on from there) */
    bool     t2_armed;
    uint16_t t2_count;       /* its counter while it counts PB6's falls */
    bool     line[4];        /* CA1, CA2, CB1, CB2 as inputs */
    bool     out2[2];        /* CA2's and CB2's outputs */
    EmuTime  pulse_end[2];   /* a pulse on CA2, CB2 ends here (EMU_TIME_NEVER: none) */
} Via;

/* A chip reset at cycle 0. */
void via_init(Via *via, const ViaBus *bus);

/* /RES at cycle `now`: registers zero (the timers' and the latches' counts kept), the ports
 * inputs, the interrupts disabled. */
void via_reset(Via *via, EmuTime now);

/* Register `reg` (0-15) read and written at cycle `now`. */
uint8_t via_read(Via *via, unsigned reg, EmuTime now);
void    via_write(Via *via, unsigned reg, uint8_t value, EmuTime now);

/* A register as a read would give it, without its effects (a debugger's). */
uint8_t via_peek(const Via *via, unsigned reg, EmuTime now);

/* The time-outs counted up to `now`. */
void via_sync(Via *via, EmuTime now);

/* The cycle /IRQ is low from (now or past: low already); EMU_TIME_NEVER if no time-out will
 * pull it with no access in between. */
EmuTime via_irq_at(const Via *via);

/* What port `port` drives: its outputs, high where it is an input (PB7 timer 1's when ACR
 * says). */
uint8_t via_port_out(const Via *via, unsigned port);

/* An input line (VIA_CA1, VIA_CA2 in its input modes, VIA_CB1, VIA_CB2) at `high` from
 * `now`: its edge sets its flag. */
void via_set_line(Via *via, unsigned line, bool high, EmuTime now);

/* A fall of PB6 at `now`: timer 2 counts it in its pulse mode. */
void via_count_pb6(Via *via, EmuTime now);

/* CA2's or CB2's output (VIA_CA2, VIA_CB2) at `now`. */
bool via_control_out(const Via *via, unsigned line, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_VIA_VIA_H */
