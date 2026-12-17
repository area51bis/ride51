/*
 * emu/zx/zx_snapshot.h - Snapshots: SNA and Z80 (06 §1, D-052 step 2c).
 *
 * A snapshot is a machine's state in a file: registers, memory, border and
 * interrupt mode. Both formats are read and written.
 *
 * SNA: the 48K's (the 27-byte header and the 48 KB of RAM, PC on the
 * stack as the format has it: loading pops it, saving pushes it into the
 * file's copy of the memory, never into the running machine) and the
 * 128K's (the same with the bank at C000h, then PC, port 7FFDh, whether
 * TR-DOS is paged in and the other banks; fmt_zx_sna.h).
 * Z80: versions 1 (compressed or not), 2 and 3, for the 48K hardware types
 * (48K, and 48K with Interface 1 or MGT, whose devices are not emulated)
 * and the 128K ones (128K, with Interface 1 or MGT, and the +2, which runs
 * as a 128K): port 7FFDh, the AY's registers, the eight banks. Version 3's
 * T-state counter puts the CPU at the same T-state of the frame, so a
 * saved and loaded machine runs on exactly as it would have. Saving writes
 * version 3, compressed.
 * SZX (Spectaculator's zx-state, as FUSE and most current emulators
 * write it): blocks Z80R (registers, the frame's T-state, MEMPTR, HALT),
 * SPCR (border, 7FFDh), RAMP (each bank, raw or zlib-compressed), AY,
 * B128 (the Beta 128: TR-DOS paged in, the seek's direction, the system
 * register and the controller's registers; a command under way is not
 * kept, the controller is idle after loading); the
 * header's late-timings flag (it turns them on; without it the machine
 * keeps its own); other blocks (keyboard, joysticks, tape,
 * Multiface...) are skipped. Models 48K, 128K, +2 (as a 128K) and
 * Pentagon 128 (Z80's hardware type 9, SZX's machine 7); the Inves
 * Spectrum+ as a 48K (no format has it: its RAM under the ROM is not
 * kept). Saving writes the banks raw.
 *
 * A snapshot is of one model: zx_snapshot_model tells which, and loading
 * it into a machine of another model is refused (the front end makes the
 * machine the file needs first), except a 128K SNA (zx_snapshot_fits)
 * and a 48K's into the Inves.
 */
#ifndef EMU_ZX_ZX_SNAPSHOT_H
#define EMU_ZX_ZX_SNAPSHOT_H

#include "emu/zx/zx_machine.h"

CORE_EXTERN_C_BEGIN

typedef enum ZxSnapshotFormat {
    ZX_SNAPSHOT_SNA,
    ZX_SNAPSHOT_Z80,
    ZX_SNAPSHOT_SZX
} ZxSnapshotFormat;

/* The format a file name's extension gives (".sna", ".z80", ".szx", any
 * case). */
bool zx_snapshot_format_of(const char *name, ZxSnapshotFormat *format);

/* The model a snapshot is of (NULL: not a snapshot of a model there is;
 * loading it says why). */
const ZxModel *zx_snapshot_model(ZxSnapshotFormat format, const uint8_t *data, size_t size);

/* Whether a machine of `model` loads the snapshot: one of its own model
 * (as formats know it: the Inves a 48K), or a 128K SNA (the format does
 * not tell the 128K from the Pentagon) on any model with the 128K's banks
 * and paging. True for what is not a snapshot of a model there is
 * (loading it says why). */
bool zx_snapshot_fits(ZxSnapshotFormat format, const uint8_t *data, size_t size,
                      const ZxModel *model);

/* Replaces the machine's state with the snapshot's. On an error the
 * machine is left as it was. */
CoreStatus zx_snapshot_load(ZxMachine *machine, ZxSnapshotFormat format, const uint8_t *data,
                            size_t size, CoreError *error);

/* The machine's state as a file; `*out` is allocated with core_alloc (the
 * caller frees it). Fails for an SNA whose stack is in the ROM, and on a
 * ZX81 (D-146: its state in a file of its own, not done yet). */
CoreStatus zx_snapshot_save(const ZxMachine *machine, ZxSnapshotFormat format, uint8_t **out,
                            size_t *size, CoreError *error);

/* Z80's compression of a page or of version 1's memory (ED ED n b runs);
 * exposed for its tests. `out` must hold zx_snapshot_compress_bound(size)
 * bytes; returns the compressed length. */
size_t zx_snapshot_compress_bound(size_t size);
size_t zx_snapshot_compress(const uint8_t *in, size_t size, uint8_t *out);

/* Expands into exactly `size` bytes; false if the data is cut or runs over. */
bool zx_snapshot_expand(const uint8_t *in, size_t in_size, uint8_t *out, size_t size);

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_SNAPSHOT_H */
