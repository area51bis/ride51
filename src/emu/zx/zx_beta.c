/*
 * emu/zx/zx_beta.c - The Beta 128 disk interface (see zx_beta.h).
 */
#include "emu/zx/zx_beta.h"

#define SYSTEM_DRIVE  0x03u
#define SYSTEM_RESET  0x04u   /* 0: the controller held in reset */
#define SYSTEM_HLT    0x08u
#define SYSTEM_SIDE0  0x10u   /* 1: the first side */
#define SYSTEM_MFM    0x20u

#define READ_INTRQ 0x80u
#define READ_DRQ   0x40u

void zx_beta_init(ZxBeta *b, uint32_t cpu_hz)
{
    disk_wd_init(&b->fdc, cpu_hz);
    b->system = 0;
    b->paged = false;
}

void zx_beta_fini(ZxBeta *b)
{
    disk_wd_fini(&b->fdc);
}

static void write_system(ZxBeta *b, uint8_t value, EmuTime now)
{
    b->system = value;
    disk_wd_select(&b->fdc, value & SYSTEM_DRIVE, (value & SYSTEM_SIDE0) ? 0u : 1u, now);
    b->fdc.hlt = (value & SYSTEM_HLT) != 0;
    b->fdc.fm = !(value & SYSTEM_MFM);
    disk_wd_master_reset(&b->fdc, !(value & SYSTEM_RESET), now);
}

void zx_beta_reset(ZxBeta *b, EmuTime now)
{
    disk_wd_power_on(&b->fdc);
    write_system(b, 0x00, now);
}

/* The controller's registers by A5 and A6. */
typedef uint8_t (*RegRead)(DiskWd1793 *fdc, EmuTime now);
typedef void (*RegWrite)(DiskWd1793 *fdc, uint8_t value, EmuTime now);
static const RegRead REG_READ[4] = { disk_wd_read_status, disk_wd_read_track, disk_wd_read_sector,
                                     disk_wd_read_data };
static const RegWrite REG_WRITE[4] = { disk_wd_write_command, disk_wd_write_track,
                                       disk_wd_write_sector, disk_wd_write_data };

uint8_t zx_beta_read(ZxBeta *b, uint16_t port, EmuTime now)
{
    if (port & 0x80u) {
        return (uint8_t)((disk_wd_intrq(&b->fdc, now) ? READ_INTRQ : 0u) |
                         (disk_wd_drq(&b->fdc, now) ? READ_DRQ : 0u));
    }
    return REG_READ[(port >> 5) & 3u](&b->fdc, now);
}

void zx_beta_write(ZxBeta *b, uint16_t port, uint8_t value, EmuTime now)
{
    if (port & 0x80u) {
        write_system(b, value, now);
    } else {
        REG_WRITE[(port >> 5) & 3u](&b->fdc, value, now);
    }
}
