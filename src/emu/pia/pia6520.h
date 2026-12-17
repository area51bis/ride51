/*
 * emu/pia/pia6520.h - The MOS 6520 PIA (the Motorola 6821's), as the Atari 8-bit computers have
 * it (22 §1, D-148).
 *
 * Four registers (RS1, RS0): 0 port A's output register or its direction (CRA bit 2 clear),
 * 1 CRA, 2 port B's or its direction (CRB bit 2), 3 CRB.
 *
 * A control register: bits 0-1 C1 (bit 0 its IRQ enabled, bit 1 the edge that sets bit 7: 0
 * falling, 1 rising); bit 2 the output register (1) or the direction (0) at the port's address;
 * bits 3-5 C2: bit 5 clear an input (bit 4 the edge that sets bit 6, bit 3 its IRQ enabled), set
 * an output: bit 4 set held at bit 3's level; bit 4 clear the handshake (bit 3 clear: low after
 * the port's access, high at C1's active edge) or a pulse (bit 3 set: low for the cycle after
 * the access). The access is port A's read, port B's write. Bits 6 (C2's flag, an input only)
 * and 7 (C1's) are read only; reading the port's output register clears both.
 *
 * C2 driven low and then made a rising-edge input sets its flag, as Acid800 measured on the
 * Atari's chip, the sides differently: on A a low output (CR 30h) leaves a rise pending
 * through the handshake and the high output (20h, 38h) to an input watching for rises (10h,
 * 18h); on B the low output then the high one (30h, 38h; the handshake between them allowed)
 * leaves it pending to any input mode. Other modes drop it.
 *
 * /IRQA and /IRQB are low while a flag and its enable are set (pia_irq).
 *
 * Ports: an output bit drives its output register's level, an input is pulled up (pia_port_out);
 * port A reads the pins (the machine's levels ANDed with the outputs'), port B its output
 * register where it drives and the pins elsewhere.
 *
 * Time: `now` (the machine's cycles) only marks the pulse's cycle: C2's level asked at a time.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_PIA_PIA6520_H
#define EMU_PIA_PIA6520_H

#include "emu/common/emu_clock.h"

CORE_EXTERN_C_BEGIN

#define PIA_PORT_A 0u
#define PIA_PORT_B 1u

/* The registers. */
#define PIA_PRA 0u
#define PIA_CRA 1u
#define PIA_PRB 2u
#define PIA_CRB 3u

#define PIA_CR_IRQ1    0x80u   /* C1's flag */
#define PIA_CR_IRQ2    0x40u   /* C2's flag */
#define PIA_CR_OUTPUT  0x04u   /* the port's address is its output register */

typedef struct PiaSide {
    uint8_t out;         /* the output register */
    uint8_t ddr;         /* the directions: 1 an output */
    uint8_t cr;          /* the control register, its flags in bits 6-7 */
    bool    c1;          /* C1's level */
    bool    c2;          /* C2's level as an input */
    bool    c2_low;      /* as an output in the handshake: low since the access */
    EmuTime pulse_at;    /* as a pulse: the cycle it is low (EMU_TIME_NEVER: none) */
    bool    c2_rise;     /* a rise pending for C2's flag when it becomes an input */
    bool    c2_held_low; /* B: C2 last held low by CR (30h) */
} PiaSide;

typedef struct Pia6520 {
    PiaSide side[2];     /* A, B */
} Pia6520;

/* /RESET: every register zero (the ports inputs, C1 and C2 inputs), the lines high. */
void pia_reset(Pia6520 *pia);

/* Register `reg` (0-3) read at `now`, `pins` the machine's levels on the port's pins. Reading
 * an output register clears its flags (and starts port A's handshake). */
uint8_t pia_read(Pia6520 *pia, unsigned reg, uint8_t pins, EmuTime now);

/* The same without its effects (a debugger's look). */
uint8_t pia_peek(const Pia6520 *pia, unsigned reg, uint8_t pins);

/* Register `reg` (0-3) written at `now`. */
void pia_write(Pia6520 *pia, unsigned reg, uint8_t value, EmuTime now);

/* Port A or B as the chip drives it: its outputs, the inputs high (pulled up). */
uint8_t pia_port_out(const Pia6520 *pia, unsigned port);

/* C1 (`c2` false) or C2 (true) of a port set to `high` by the machine: its active edge sets the
 * flag (and ends the handshake on C1). */
void pia_set_line(Pia6520 *pia, unsigned port, bool c2, bool high);

/* C2's level at `now` as the chip drives it (an input: high). */
bool pia_c2_out(const Pia6520 *pia, unsigned port, EmuTime now);

/* /IRQA (port 0) or /IRQB (1) low: a flag with its enable set. */
bool pia_irq(const Pia6520 *pia, unsigned port);

CORE_EXTERN_C_END

#endif /* EMU_PIA_PIA6520_H */
