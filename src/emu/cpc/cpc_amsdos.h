/*
 * emu/cpc/cpc_amsdos.h - What an AMSDOS disk holds, read from its image
 * (15 §9 step 6): the program a front end runs from it.
 *
 * The directory is the first 2 KB of the format's first sectors: the
 * data format's (track 0, sectors C1h-C4h), the system format's (track 2,
 * 41h-44h). An entry is 32 bytes: its user (E5h: free), its name (8) and
 * extension (3, bit 7 of each flags), its extent, its records, its 1 KB
 * blocks (two sectors each, counted from the directory's first sector).
 *
 * Thread-safety: none needed (reads the image only).
 */
#ifndef EMU_CPC_CPC_AMSDOS_H
#define EMU_CPC_CPC_AMSDOS_H

#include "emu/cpc/cpc_program.h"
#include "emu/disk/disk.h"

CORE_EXTERN_C_BEGIN

#define CPC_AMSDOS_NAME_MAX 13   /* "NAME.EXT" and its 0 */

/* The program RUN" runs from `disk`: DISC (the commercial disks'
 * convention) if it is there, else its first file of BASIC or binary
 * code (.BAS, .BIN or none), as RUN"`name` takes it ("GAME", or
 * "GAME.EXT" for another extension). False if the disk has no AMSDOS
 * directory or no such file. */
bool cpc_amsdos_program(const Disk *disk, char name[CPC_AMSDOS_NAME_MAX]);

/* That program, if it is binary code with AMSDOS's header (its checksum right): where it loads
 * and starts, its bytes. False for BASIC, a file without a header, a sector not there: RUN"
 * runs those. */
bool cpc_amsdos_read_program(const Disk *disk, CpcProgram *program);

CORE_EXTERN_C_END

#endif /* EMU_CPC_CPC_AMSDOS_H */
