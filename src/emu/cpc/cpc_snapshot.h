/*
 * emu/cpc/cpc_snapshot.h - SNA snapshots of the CPC (15 §9 step 3, D-083).
 *
 * The "MV - SNA" format, versions 1 to 3, as Caprice32's sources read and
 * write it: a 256-byte header, then the RAM (64 or 128 KB, its size in KB
 * in the header). The header: the Z80's registers (pairs low byte first),
 * the Gate Array's pen, inks (hardware numbers), mode and ROM register
 * and RAM configuration, the CRTC's selected register and registers, the
 * upper ROM, the PPI's ports and control, the AY's selected register and
 * registers; version 2 the model (0 the 464, 1 the 664, 2 the 6128);
 * version 3 the CRTC's type and counters (its address, character, row,
 * raster and adjust counters, the syncs' counters and flags) and the
 * Gate Array's interrupt counter, its VSYNC delay and a pending
 * interrupt.
 *
 * Saved as version 3. Loaded: the machine is reset, then set as the
 * header says.
 *
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_CPC_CPC_SNAPSHOT_H
#define EMU_CPC_CPC_SNAPSHOT_H

#include "emu/cpc/cpc_machine.h"
#include "fileformat/cpc/fmt_cpc_sna.h"

CORE_EXTERN_C_BEGIN

#define CPC_SNAPSHOT_HEADER FMT_CPC_SNA_HEADER

/* The model a snapshot is of (version 1: by its RAM, 128 KB a 6128), and
 * the CRTC type it says (version 3; else -1). False with why when it is
 * not one or is of a model not emulated (the 664, the Plus range). */
bool cpc_snapshot_model(const uint8_t *data, size_t size, const CpcModel **model, int *crtc,
                        CoreError *error);

/* Loads a snapshot into `machine` (of the snapshot's model). */
CoreStatus cpc_snapshot_load(CpcMachine *machine, const uint8_t *data, size_t size,
                             CoreError *error);

/* The machine as a version 3 snapshot (`*out` core_alloc'd). */
void cpc_snapshot_save(const CpcMachine *machine, uint8_t **out, size_t *size);

CORE_EXTERN_C_END

#endif /* EMU_CPC_CPC_SNAPSHOT_H */
