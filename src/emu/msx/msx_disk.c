/*
 * emu/msx/msx_disk.c - The disk interface and the MSX's images (see msx_disk.h).
 */
#include "emu/msx/msx_disk.h"

#include "core/alloc.h"

#include <string.h>

/* ---- The interface ---------------------------------------------------------------- */

#define REGISTERS   0x3FF8u      /* in a page: the WD2793's four, then the interface's */
#define REG_SIDE    0x3FFCu
#define REG_DRIVE   0x3FFDu
#define REG_STATUS  0x3FFFu
#define DRIVE_MOTOR 0x80u
#define STATUS_INTRQ 0x40u       /* low while INTRQ */
#define STATUS_DRQ   0x80u       /* low while DRQ */
#define NO_DRIVE    3u           /* the controller's drive the interface leaves empty */

typedef uint8_t (*RegRead)(DiskWd1793 *fdc, EmuTime now);
typedef void (*RegWrite)(DiskWd1793 *fdc, uint8_t value, EmuTime now);
static const RegRead REG_READ[4] = { disk_wd_read_status, disk_wd_read_track,
                                     disk_wd_read_sector, disk_wd_read_data };
static const RegWrite REG_WRITE[4] = { disk_wd_write_command, disk_wd_write_track,
                                       disk_wd_write_sector, disk_wd_write_data };

const MsxDiskStyle msx_disk_nms1200 = { 2, 0x02 };
const MsxDiskStyle msx_disk_nms8245 = { 1, 0x06 };

/* 3FFDh's drive bits: 00 and 10 drive A, 01 B, 11 none. */
static const uint8_t DRIVE_OF[4] = { 0, 1, 0, NO_DRIVE };

/* The selection, the motor and READY from 3FFCh and 3FFDh. */
static void select(MsxDiskIf *d, EmuTime now)
{
    unsigned drive = DRIVE_OF[d->drive & 3u];
    drive = drive < d->style->drives ? drive : NO_DRIVE;
    disk_wd_select(&d->fdc, drive, d->side & 1u, now);
    d->fdc.ready = (d->drive & DRIVE_MOTOR) && drive != NO_DRIVE &&
                   disk_present(&d->fdc.drives[drive].disk);
}

static int read_io(void *device, uint16_t address, EmuTime now)
{
    MsxDiskIf *d = (MsxDiskIf *)device;
    uint8_t value;
    address &= MSX_PAGE_SIZE - 1u;
    if (address < REGISTERS) {
        return -1;                                        /* the ROM, or nothing */
    }
    if (address < REG_SIDE) {
        return REG_READ[address - REGISTERS](&d->fdc, now);
    }
    if (address == REG_STATUS) {
        value = 0xFF;
        value &= disk_wd_intrq(&d->fdc, now) ? (uint8_t)~STATUS_INTRQ : 0xFFu;
        value &= disk_wd_drq(&d->fdc, now) ? (uint8_t)~STATUS_DRQ : 0xFFu;
        return value;
    }
    return address == REG_SIDE ? d->side : address == REG_DRIVE ? d->drive : 0xFF;
}

static bool write_io(void *device, uint16_t address, uint8_t value, EmuTime now)
{
    MsxDiskIf *d = (MsxDiskIf *)device;
    address &= MSX_PAGE_SIZE - 1u;
    if (address >= REGISTERS && address < REG_SIDE) {
        REG_WRITE[address - REGISTERS](&d->fdc, value, now);
    } else if (address == REG_SIDE || address == REG_DRIVE) {
        *(address == REG_SIDE ? &d->side : &d->drive) = value;
        select(d, now);
    }
    return false;
}

CoreStatus msx_disk_if_open(MsxDiskIf *d, const MsxDiskStyle *style, const uint8_t *rom,
                            size_t size, uint32_t cpu_hz, const uint8_t *unmapped,
                            CoreError *error)
{
    unsigned page;
    memset(d, 0, sizeof *d);
    if (rom != NULL && size != MSX_DISK_ROM_SIZE) {
        return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                              "a disk interface's ROM is 16 KB, not %zu bytes", size);
    }
    d->style = style;
    d->rom = (uint8_t *)core_alloc(MSX_DISK_ROM_SIZE);
    if (rom != NULL) {
        memcpy(d->rom, rom, MSX_DISK_ROM_SIZE);
    } else {
        memset(d->rom, 0xFF, MSX_DISK_ROM_SIZE);
    }
    disk_wd_init(&d->fdc, cpu_hz);
    d->fdc.wired = (uint8_t)((1u << style->drives) - 1u);   /* 11 selects none (openMSX's) */
    d->fdc.ready_wired = true;
    d->fdc.hlt = true;
    msx_slot_clear(&d->slot, unmapped);
    d->slot.read[2] = msx_half_base(d->rom, 2);
    d->slot.read[3] = msx_half_base(d->rom + MSX_HALF_SIZE, 3);
    for (page = 0; page < 4; page++) {
        if (style->register_pages & (1u << page)) {
            d->slot.io[page * 2u + 1u] = MSX_IO_READ | MSX_IO_WRITE;
        }
    }
    d->slot.read_io = read_io;
    d->slot.write_io = write_io;
    d->slot.device = d;
    return CORE_STATUS_OK;
}

void msx_disk_if_close(MsxDiskIf *d)
{
    if (d->rom == NULL) {
        return;
    }
    disk_wd_fini(&d->fdc);
    core_free(d->rom);
    memset(d, 0, sizeof *d);
}

void msx_disk_if_reset(MsxDiskIf *d, EmuTime now)
{
    disk_wd_master_reset(&d->fdc, true, now);
    disk_wd_master_reset(&d->fdc, false, now);
    d->side = 0;
    d->drive = NO_DRIVE;
    select(d, now);
}

bool msx_disk_if_insert(MsxDiskIf *d, unsigned drive, Disk *image, EmuTime now)
{
    if (drive >= d->style->drives) {
        return false;
    }
    disk_wd_sync(&d->fdc, now);
    disk_wd_insert(&d->fdc, drive, image);
    select(d, now);
    return true;
}

void msx_disk_if_eject(MsxDiskIf *d, unsigned drive, EmuTime now)
{
    disk_wd_sync(&d->fdc, now);
    disk_wd_eject(&d->fdc, drive % MSX_DISK_DRIVES);
    select(d, now);
}

/* ---- Images ----------------------------------------------------------------------- */

#define SECTOR_SIZE  512u
#define SIZE_CODE    2u          /* 512 bytes */
#define CYLINDERS    80u

static const DiskLayout MSX_LAYOUT = { 84, true };   /* as MSX-DOS formats */

/* The raw images' sizes: sides and sectors a track. */
static const struct {
    size_t   size;
    unsigned sides, sectors;
} RAW[] = {
    { 368640, 1, 9 },  /* 360 KB */
    { 737280, 2, 9 },  /* 720 KB */
    { 327680, 1, 8 },  /* 320 KB */
    { 655360, 2, 8 },  /* 640 KB */
};

const DiskFormat msx_disk_format = { "DSK", "*.dsk", msx_disk_open, msx_disk_save };

static void format_raw(Disk *d, const uint8_t *data, unsigned sides, unsigned sectors)
{
    unsigned c, s, n;
    disk_create(d, CYLINDERS, sides);
    for (c = 0; c < CYLINDERS; c++) {
        for (s = 0; s < sides; s++) {
            DiskSector list[9];
            for (n = 0; n < sectors; n++) {
                DiskSector *x = &list[n];
                memset(x, 0, sizeof *x);
                x->track = (uint8_t)c;
                x->side = (uint8_t)s;
                x->sector = (uint8_t)(n + 1u);
                x->size_code = SIZE_CODE;
                x->data = data + (((size_t)c * sides + s) * sectors + n) * SECTOR_SIZE;
            }
            disk_format_track(d, c, s, list, sectors, &MSX_LAYOUT);
        }
    }
    d->modified = false;
}

CoreStatus msx_disk_open(Disk *d, const uint8_t *data, size_t size, CoreError *error)
{
    unsigned i;
    if (size >= 8 && (memcmp(data, "MV - CPC", 8) == 0 || memcmp(data, "EXTENDED", 8) == 0)) {
        return disk_open_dsk(d, data, size, error);
    }
    for (i = 0; i < CORE_ARRAY_COUNT(RAW); i++) {
        if (RAW[i].size == size) {
            format_raw(d, data, RAW[i].sides, RAW[i].sectors);
            return CORE_STATUS_OK;
        }
    }
    return core_error_set(error, CORE_STATUS_PARSE_ERROR,
                          "DSK: %zu bytes is not a disk of 320, 360, 640 or 720 KB", size);
}

/* Sector `number` (512 bytes) of track (c, s) into `out`; false if it has none. */
static bool read_sector(const Disk *d, unsigned c, unsigned s, unsigned number, uint8_t *out)
{
    DiskFound found[DISK_MOST_SECTORS];
    unsigned n = disk_scan(d, c, s, found, DISK_MOST_SECTORS), i;
    for (i = 0; i < n; i++) {
        if (found[i].sector == number && found[i].size_code == SIZE_CODE &&
            !(found[i].flags & DISK_SECTOR_NO_DATA)) {
            disk_read(d, c, s, found[i].data_at, out, SECTOR_SIZE);
            return true;
        }
    }
    return false;
}

CoreStatus msx_disk_save(const Disk *d, uint8_t **out, size_t *size, CoreError *error)
{
    unsigned sectors = 9, c, s, n;
    uint8_t probe[SECTOR_SIZE], *data;
    size_t at = 0;
    if (d->cylinders < CYLINDERS || d->sides == 0 || d->sides > 2u) {
        return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                              "DSK: not a disk of 80 tracks of one or two sides");
    }
    if (!read_sector(d, 0, 0, 9, probe)) {
        sectors = 8;
    }
    data = (uint8_t *)core_alloc((size_t)CYLINDERS * d->sides * sectors * SECTOR_SIZE);
    for (c = 0; c < CYLINDERS; c++) {
        for (s = 0; s < d->sides; s++) {
            for (n = 1; n <= sectors; n++, at += SECTOR_SIZE) {
                if (!read_sector(d, c, s, n, data + at)) {
                    core_free(data);
                    return core_error_set(error, CORE_STATUS_UNSUPPORTED,
                                          "DSK: track %u side %u has no sector %u of 512 "
                                          "bytes", c, s, n);
                }
            }
        }
    }
    *out = data;
    *size = at;
    return CORE_STATUS_OK;
}

/* MSX-DOS's boot sector's BPB for 360 and 720 KB: media, sectors a FAT, total sectors. */
void msx_disk_blank(Disk *disk, unsigned sides)
{
    unsigned total = CYLINDERS * sides * 9u, fat = sides == 2 ? 3u : 2u;
    size_t size = (size_t)total * SECTOR_SIZE;
    uint8_t *data = (uint8_t *)core_alloc_zero(size);
    uint8_t media = sides == 2 ? 0xF9 : 0xF8;
    unsigned i;
    data[0] = 0xEB;                     /* EBh: the Disk ROM calls the boot code at 1Eh */
    data[1] = 0xFE;
    data[2] = 0x90;
    memcpy(data + 3, "RIDE51  ", 8);
    data[11] = 0x00;                    /* 512 bytes a sector */
    data[12] = 0x02;
    data[13] = 2;                       /* sectors a cluster */
    data[14] = 1;                       /* reserved */
    data[16] = 2;                       /* FATs */
    data[17] = 112;                     /* root entries */
    data[19] = (uint8_t)total;
    data[20] = (uint8_t)(total >> 8);
    data[21] = media;
    data[22] = (uint8_t)fat;
    data[24] = 9;                       /* sectors a track */
    data[26] = (uint8_t)sides;
    /* The boot code the Disk ROM calls at 1Eh: at its start (CF clear) RET; to boot (CF set),
     * no MSX-DOS here, JP 4022h, BASIC's start (a RET there would go on into MSX-DOS). */
    data[0x1E] = 0xD0;                  /* RET NC */
    data[0x1F] = 0xC3;                  /* JP 4022h */
    data[0x20] = 0x22;
    data[0x21] = 0x40;
    for (i = 0; i < 2; i++) {
        uint8_t *f = data + (1u + i * fat) * SECTOR_SIZE;
        f[0] = media;
        f[1] = 0xFF;
        f[2] = 0xFF;
    }
    format_raw(disk, data, sides, 9);
    core_free(data);
}
