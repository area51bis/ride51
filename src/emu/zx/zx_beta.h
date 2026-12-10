/*
 * emu/zx/zx_beta.h - The Beta 128 disk interface (D-060's Pentagon step
 * 2), built into the Pentagon.
 *
 * A WD1793 at 1 MHz (disk_wd1793) with four drives, TR-DOS's ROM and a
 * system register. The machine pages the ROM in when the CPU fetches an
 * opcode from 3D00h-3DFFh with the 48K BASIC's ROM in, and out when it
 * fetches one from 4000h or above (zx_machine); only while it is in do
 * the interface's ports answer, decoded by A0-A4 high: A7 low the
 * controller's registers by A5 and A6 (1Fh command and status, 3Fh
 * track, 5Fh sector, 7Fh data), A7 high the system register (FFh).
 * The system register written: bits 0-1 the drive, bit 2 the
 * controller's master reset (0: held), bit 3 its head load timing (HLT),
 * bit 4 the side (0: the second), bit 5 the density (1: MFM, the only
 * one disks are written in); read: bit 7 INTRQ, bit 6 DRQ, the others 0.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_ZX_ZX_BETA_H
#define EMU_ZX_ZX_BETA_H

#include "emu/disk/disk_wd1793.h"

CORE_EXTERN_C_BEGIN

#define ZX_BETA_PORT_MASK  0x001Fu   /* A0-A4 high */
#define ZX_BETA_PORT_VALUE 0x001Fu

typedef struct ZxBeta {
    DiskWd1793 fdc;
    uint8_t  system;      /* the last byte written to port FFh */
    bool     paged;       /* TR-DOS's ROM at 0000h, the ports answering */
} ZxBeta;

void zx_beta_init(ZxBeta *beta, uint32_t cpu_hz);
void zx_beta_fini(ZxBeta *beta);

/* The machine's reset at `now`: the system register cleared (the
 * controller held in reset until TR-DOS writes it). */
void zx_beta_reset(ZxBeta *beta, EmuTime now);

/* A port of the interface (port & ZX_BETA_PORT_MASK == _VALUE) at `now`. */
uint8_t zx_beta_read(ZxBeta *beta, uint16_t port, EmuTime now);
void    zx_beta_write(ZxBeta *beta, uint16_t port, uint8_t value, EmuTime now);

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_BETA_H */
