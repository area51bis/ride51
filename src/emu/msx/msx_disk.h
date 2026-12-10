/*
 * emu/msx/msx_disk.h - The MSX's disk interface and disk images (16 §8,
 * §9 step 5).
 *
 * The interface: Philips's (openMSX's "Philips" style), a WD2793 (the
 * WD1793's commands: emu/disk) and its ROM (Disk BASIC, the user's: 16 KB
 * in page 1): the NMS 1200 cartridge's, with two drives, or one built into
 * a machine (the NMS 8245's, one drive). The controller's registers are a
 * page's last bytes (page 1's, in the ROM's place; the NMS 8245's page 2's
 * too: MsxDiskStyle):
 *   3FF8h-3FFBh  the WD2793: status/command, track, sector, data
 *   3FFCh        the side (bit 0); read back as written
 *   3FFDh        the drive (bits 1-0: 00 or 10 A, 01 B, 11 none) and
 *                the motor (bit 7); read back as written
 *   3FFEh        nothing (FFh)
 *   3FFFh        read: bit 6 low while INTRQ, bit 7 low while DRQ
 * The rest of pages 0, 2 and 3 is empty. READY is the selected drive's: a
 * disk in, the motor on; a drive the interface has not is never ready.
 *
 * Images (.dsk): the sectors one after the other, track by track, side
 * by side (raw: 360 KB one side, 720 KB two, 80 tracks of 9 sectors of
 * 512 bytes; 320 and 640 KB with 8), laid out as MSX-DOS formats them
 * (gap 3 of 84 bytes, an index mark); or the CPC's DSK (standard or
 * extended), by its header. Saved raw.
 *
 * Ownership: the interface owns its ROM's copy (msx_disk_if_close).
 * Thread-safety: none; on the machine's thread.
 */
#ifndef EMU_MSX_MSX_DISK_H
#define EMU_MSX_MSX_DISK_H

#include "emu/disk/disk_image.h"
#include "emu/disk/disk_wd1793.h"
#include "emu/msx/msx_slot.h"

CORE_EXTERN_C_BEGIN

#define MSX_DISK_DRIVES   2u
#define MSX_DISK_ROM_SIZE 0x4000u

/* An interface's make: its drives (1 or 2) and the pages with its registers (bit n: page n;
 * openMSX's machines). */
typedef struct MsxDiskStyle {
    uint8_t drives;
    uint8_t register_pages;
} MsxDiskStyle;

extern const MsxDiskStyle msx_disk_nms1200;   /* two drives, page 1 */
extern const MsxDiskStyle msx_disk_nms8245;   /* one drive, pages 1 and 2 */

typedef struct MsxDiskIf {
    MsxSlot             slot;
    DiskWd1793          fdc;
    const MsxDiskStyle *style;
    uint8_t            *rom;          /* MSX_DISK_ROM_SIZE */
    uint8_t             side;         /* 3FFCh as written */
    uint8_t             drive;        /* 3FFDh as written */
} MsxDiskIf;

/* An interface of `style` with `rom` (copied; MSX_DISK_ROM_SIZE bytes; NULL: FFh, the ROM
 * written later into `rom`) for a machine of `cpu_hz`, its empty pages reading `unmapped`.
 * Fails on a ROM of another size. */
CoreStatus msx_disk_if_open(MsxDiskIf *disk, const MsxDiskStyle *style, const uint8_t *rom,
                            size_t size, uint32_t cpu_hz, const uint8_t *unmapped,
                            CoreError *error);
void       msx_disk_if_close(MsxDiskIf *disk);

/* The machine's reset: the controller's master reset, no drive selected, the motor off. The
 * disks stay. */
void msx_disk_if_reset(MsxDiskIf *disk, EmuTime now);

/* A disk into drive `drive` (taken: left empty; one the interface has not: false, left as
 * it is), or out. */
bool msx_disk_if_insert(MsxDiskIf *disk, unsigned drive, Disk *image, EmuTime now);
void msx_disk_if_eject(MsxDiskIf *disk, unsigned drive, EmuTime now);

CORE_INLINE Disk *msx_disk_if_disk(MsxDiskIf *disk, unsigned drive)
{
    return &disk->fdc.drives[drive % MSX_DISK_DRIVES].disk;
}

/* The MSX's images: raw sectors, or a CPC DSK by its header. */
extern const DiskFormat msx_disk_format;
CoreStatus msx_disk_open(Disk *disk, const uint8_t *data, size_t size, CoreError *error);
CoreStatus msx_disk_save(const Disk *disk, uint8_t **out, size_t *size, CoreError *error);

/* A blank disk as MSX-DOS formats it: `sides` 1 (360 KB) or 2 (720 KB), its boot sector, FATs
 * (media F8h or F9h) and root directory empty. */
void msx_disk_blank(Disk *disk, unsigned sides);

CORE_EXTERN_C_END

#endif /* EMU_MSX_MSX_DISK_H */
