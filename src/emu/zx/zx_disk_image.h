/*
 * emu/zx/zx_disk_image.h - The Spectrum's disk images (D-060's Pentagon
 * steps 2 and 3, D-080): TR-DOS's own formats beside the shared ones
 * (emu/disk/disk_image.h), and the list of those the Spectrum takes.
 * - TRD: TR-DOS's sectors in order (fmt_zx_trd.h), laid out as TR-DOS
 *   formats a disk (sectors 1, 9, 2, 10... around a track); saved when
 *   every track holds sectors 1-16 of 256 bytes.
 * - SCL: TR-DOS's files (fmt_zx_scl.h), as a TRD of them; saved as the
 *   files of the disk's catalogue (the deleted left out).
 *
 * Thread-safety: pure functions.
 */
#ifndef EMU_ZX_ZX_DISK_IMAGE_H
#define EMU_ZX_ZX_DISK_IMAGE_H

#include "emu/disk/disk_image.h"

CORE_EXTERN_C_BEGIN

extern const DiskFormat zx_disk_format_trd;
extern const DiskFormat zx_disk_format_scl;

/* The format of the Spectrum's (TRD, SCL, FDI, UDI, TD0, DSK) a file
 * name's extension gives, or NULL. */
const DiskFormat *zx_disk_format_of(const char *name);

CoreStatus zx_disk_open_trd(Disk *disk, const uint8_t *data, size_t size, CoreError *error);
CoreStatus zx_disk_save_trd(const Disk *disk, uint8_t **out, size_t *size, CoreError *error);
CoreStatus zx_disk_open_scl(Disk *disk, const uint8_t *data, size_t size, CoreError *error);
CoreStatus zx_disk_save_scl(const Disk *disk, uint8_t **out, size_t *size, CoreError *error);

CORE_EXTERN_C_END

#endif /* EMU_ZX_ZX_DISK_IMAGE_H */
