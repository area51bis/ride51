/*
 * emu/zx/zx_disk_image.h - Disk image files as disks (D-060's Pentagon
 * steps 2 and 3).
 *
 * Each format becomes the tracks a drive's head would meet (zx_disk) and
 * comes back from them, chosen by the file's extension:
 * - TRD: TR-DOS's sectors in order (zxformat_trd.h), laid out as TR-DOS
 *   formats a disk (sectors 1, 9, 2, 10... around a track); saved when
 *   every track holds sectors 1-16 of 256 bytes.
 * - SCL: TR-DOS's files (zxformat_scl.h), as a TRD of them; saved as the
 *   files of the disk's catalogue (the deleted left out).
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
 * - DSK (standard and extended, the +3's and the Amstrad CPC's;
 *   zx_disk_dsk.c): each track's sectors with the µPD765's status bytes,
 *   weak sectors, sectors shorter than their size; laid out with the
 *   µPD765's IBM layout and the track's gap 3; saved as extended.
 * Sector-level formats are laid out with the gaps the WD1793 writes,
 * gap 3 shortened when a track's sectors need it; a track whose sectors
 * cannot fit in 6250 bytes is refused.
 *
 * Thread-safety: pure functions.
 */
#ifndef EMU_ZX_ZX_DISK_IMAGE_H
#define EMU_ZX_ZX_DISK_IMAGE_H

#include "emu/zx/zx_disk.h"

CORE_EXTERN_C_BEGIN

typedef enum ZxDiskFormat {
    ZX_DISK_TRD,
    ZX_DISK_SCL,
    ZX_DISK_FDI,
    ZX_DISK_UDI,
    ZX_DISK_TD0,
    ZX_DISK_DSK,
    ZX_DISK_FORMAT_COUNT
} ZxDiskFormat;

/* The format a file name's extension gives (".trd" ... any case). */
bool zx_disk_format_of(const char *name, ZxDiskFormat *format);

/* The format's name, as its extension ("TRD"). */
const char *zx_disk_format_name(ZxDiskFormat format);

/* An image of `format` as a disk (`disk` is overwritten: free it before). */
CoreStatus zx_disk_open(ZxDisk *disk, ZxDiskFormat format, const uint8_t *data, size_t size,
                        CoreError *error);

/* The disk as an image of `format` (`*out` allocated with core_alloc);
 * fails when the format cannot hold it (a TRD of a disk not TR-DOS's). */
CoreStatus zx_disk_save(const ZxDisk *disk, ZxDiskFormat format, uint8_t **out, size_t *size,
                        CoreError *error);

/* Each format's own (zx_disk_open and zx_disk_save choose them). */
CoreStatus zx_disk_open_trd(ZxDisk *disk, const uint8_t *data, size_t size, CoreError *error);
CoreStatus zx_disk_save_trd(const ZxDisk *disk, uint8_t **out, size_t *size, CoreError *error);
CoreStatus zx_disk_open_scl(ZxDisk *disk, const uint8_t *data, size_t size, CoreError *error);
CoreStatus zx_disk_save_scl(const ZxDisk *disk, uint8_t **out, size_t *size, CoreError *error);
CoreStatus zx_disk_open_fdi(ZxDisk *disk, const uint8_t *data, size_t size, CoreError *error);
CoreStatus zx_disk_save_fdi(const ZxDisk *disk, uint8_t **out, size_t *size, CoreError *error);
CoreStatus zx_disk_open_udi(ZxDisk *disk, const uint8_t *data, size_t size, CoreError *error);
CoreStatus zx_disk_save_udi(const ZxDisk *disk, uint8_t **out, size_t *size, CoreError *error);
CoreStatus zx_disk_open_td0(ZxDisk *disk, const uint8_t *data, size_t size, CoreError *error);
CoreStatus zx_disk_save_td0(const ZxDisk *disk, uint8_t **out, size_t *size, CoreError *error);
CoreStatus zx_disk_open_dsk(ZxDisk *disk, const uint8_t *data, size_t size, CoreError *error);
CoreStatus zx_disk_save_dsk(const ZxDisk *disk, uint8_t **out, size_t *size, CoreError *error);

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_DISK_IMAGE_H */
