/*
 * emu/ppi/ppi8255.h - The 8255 PPI in mode 0, as the CPC (15 §1, D-083)
 * and the MSX (16 §1, D-098) use it.
 *
 * Three ports and a control register (the CPC's F4xxh-F7xxh, the MSX's
 * A8h-ABh). Writing the control
 * register with bit 7 set chooses each port's direction (bit 4 port A,
 * bit 1 port B, bit 3 port C's upper half, bit 0 its lower half: 1 is an
 * input) and clears the outputs; with bit 7 clear it sets or clears one
 * bit of port C (bits 1-3 which, bit 0 the value). A port that is an
 * input reads what the machine drives on it; an output reads its latch.
 * Modes 1 and 2 (handshakes) are wired on neither and are taken as
 * mode 0. The 40489 ASIC (CRTC type 3) has the PPI inside, and its mode
 * word leaves port C as it was (Longshot's Compendium, 29.1.2).
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_PPI_PPI8255_H
#define EMU_PPI_PPI8255_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define PPI_A_INPUT       0x10u
#define PPI_B_INPUT       0x02u
#define PPI_C_UPPER_INPUT 0x08u
#define PPI_C_LOWER_INPUT 0x01u

typedef struct Ppi8255 {
    uint8_t out[3];              /* the latches of ports A, B, C */
    uint8_t control;             /* the last mode word */
    bool    asic;                /* the 40489's: a mode word keeps port C */
} Ppi8255;

void ppi_reset(Ppi8255 *ppi, bool asic);

/* Port `port` (0-2 A-C, 3 the control) written. */
void ppi_write(Ppi8255 *ppi, unsigned port, uint8_t value);

/* Port `port` (0-2) read, `input` what the machine drives on it. */
uint8_t ppi_read(const Ppi8255 *ppi, unsigned port, uint8_t input);

/* Port A or C's bits as the chip drives them (an input's: FFh, pulled
 * up). */
uint8_t ppi_output(const Ppi8255 *ppi, unsigned port);

CORE_EXTERN_C_END

#endif /* EMU_PPI_PPI8255_H */
