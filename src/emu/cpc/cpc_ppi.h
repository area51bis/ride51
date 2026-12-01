/*
 * emu/cpc/cpc_ppi.h - The 8255 PPI, in mode 0 as the CPC uses it (15 §1,
 * D-083).
 *
 * Three ports and a control register (F4xxh-F7xxh). Writing the control
 * register with bit 7 set chooses each port's direction (bit 4 port A,
 * bit 1 port B, bit 3 port C's upper half, bit 0 its lower half: 1 is an
 * input) and clears the outputs; with bit 7 clear it sets or clears one
 * bit of port C (bits 1-3 which, bit 0 the value). A port that is an
 * input reads what the machine drives on it; an output reads its latch.
 * Modes 1 and 2 (handshakes) are not wired on the CPC and are taken as
 * mode 0. The 40489 ASIC (CRTC type 3) has the PPI inside, and its mode
 * word leaves port C as it was (Longshot's Compendium, 29.1.2).
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_CPC_CPC_PPI_H
#define EMU_CPC_CPC_PPI_H

#include "core/defs.h"

CORE_EXTERN_C_BEGIN

#define CPC_PPI_A_INPUT       0x10u
#define CPC_PPI_B_INPUT       0x02u
#define CPC_PPI_C_UPPER_INPUT 0x08u
#define CPC_PPI_C_LOWER_INPUT 0x01u

typedef struct CpcPpi {
    uint8_t out[3];              /* the latches of ports A, B, C */
    uint8_t control;             /* the last mode word */
    bool    asic;                /* the 40489's: a mode word keeps port C */
} CpcPpi;

void cpc_ppi_reset(CpcPpi *ppi, bool asic);

/* Port `port` (0-2 A-C, 3 the control) written. */
void cpc_ppi_write(CpcPpi *ppi, unsigned port, uint8_t value);

/* Port `port` (0-2) read, `input` what the machine drives on it. */
uint8_t cpc_ppi_read(const CpcPpi *ppi, unsigned port, uint8_t input);

/* Port A or C's bits as the chip drives them (an input's: FFh, pulled
 * up). */
uint8_t cpc_ppi_output(const CpcPpi *ppi, unsigned port);

CORE_EXTERN_C_END

#endif /* EMU_CPC_CPC_PPI_H */
