/*
 * emu/disk/disk_image.h - Disk image files as disks.
 *
 * Each format becomes the tracks a drive's head would meet (disk.h) and
 * comes back from them. A machine lists the formats it takes (its own
 * beside these: the Spectrum's TRD and SCL, zx_disk_image.h) and finds one
 * by a file's extension (disk_format_of).
 * - FDI: each track's sectors with their IDs, CRC flags (bit N for size
 *   code N: its CRC good), deleted marks (bit 7) and ID-only sectors
 *   (bit 6, Unreal's), in their order around the track; the
 *   write-protect byte kept.
 * - UDI: each track's bytes as the disk has them, with the bytes written
 *   with a missing clock marked: the disk exactly (MFM tracks; FM, weak
 *   bits and Fuse's compressed tracks are refused); its CRC-32 checked.
 * - TD0 (Teledisk, "TD" or "td" with its LZHUF compression): each
 *   track's sectors (data CRC errors, deleted marks, ID-only sectors;
 *   sectors without an ID are left out); its CRCs checked; saved
 *   uncompressed ("TD", data stored raw).
 * - DSK (standard and extended, the +3's and the Amstrad CPC's): each
 *   track's sectors with the µPD765's status bytes, weak sectors, sectors
 *   shorter than their size; laid out with the µPD765's IBM layout and
 *   the track's gap 3; saved as extended.
 * Sector-level formats are laid out with the gaps the WD1793 writes,
 * gap 3 shortened when a track's sectors need it; a track whose sectors
 * cannot fit in 6250 bytes is refused.
 *
 * Thread-safety: pure functions.
 */
#ifndef EMU_DISK_DISK_IMAGE_H
#define EMU_DISK_DISK_IMAGE_H

#include "emu/disk/disk.h"

CORE_EXTERN_C_BEGIN

typedef CoreStatus (*DiskOpenFn)(Disk *disk, const uint8_t *data, size_t size, CoreError *error);
typedef CoreStatus (*DiskSaveFn)(const Disk *disk, uint8_t **out, size_t *size, CoreError *error);

/* A format: its name (as its extension, "DSK"), the file names it is
 * (a pattern, "*.dsk", any case), how it opens and saves. */
typedef struct DiskFormat {
    const char *name;
    const char *pattern;
    DiskOpenFn  open;
    DiskSaveFn  save;
} DiskFormat;

extern const DiskFormat disk_format_fdi;
extern const DiskFormat disk_format_udi;
extern const DiskFormat disk_format_td0;
extern const DiskFormat disk_format_dsk;

/* The format of `formats` (a machine's list) a file name's extension
 * gives, or NULL. */
const DiskFormat *disk_format_of(const DiskFormat *const *formats, size_t count, const char *name);

/* An image of `format` as a disk (`disk` is overwritten: free it before). */
CoreStatus disk_open(Disk *disk, const DiskFormat *format, const uint8_t *data, size_t size,
                     CoreError *error);

/* The disk as an image of `format` (`*out` allocated with core_alloc);
 * fails when the format cannot hold it. */
CoreStatus disk_save(const Disk *disk, const DiskFormat *format, uint8_t **out, size_t *size,
                     CoreError *error);

/* Each format's own (disk_open and disk_save choose them). */
CoreStatus disk_open_fdi(Disk *disk, const uint8_t *data, size_t size, CoreError *error);
CoreStatus disk_save_fdi(const Disk *disk, uint8_t **out, size_t *size, CoreError *error);
CoreStatus disk_open_udi(Disk *disk, const uint8_t *data, size_t size, CoreError *error);
CoreStatus disk_save_udi(const Disk *disk, uint8_t **out, size_t *size, CoreError *error);
CoreStatus disk_open_td0(Disk *disk, const uint8_t *data, size_t size, CoreError *error);
CoreStatus disk_save_td0(const Disk *disk, uint8_t **out, size_t *size, CoreError *error);
CoreStatus disk_open_dsk(Disk *disk, const uint8_t *data, size_t size, CoreError *error);
CoreStatus disk_save_dsk(const Disk *disk, uint8_t **out, size_t *size, CoreError *error);

CORE_EXTERN_C_END

#endif /* EMU_DISK_DISK_IMAGE_H */
