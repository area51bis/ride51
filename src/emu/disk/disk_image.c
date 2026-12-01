/*
 * emu/disk/disk_image.c - Formats found and used (see disk_image.h).
 * Each format's own is in its file.
 */
#include "emu/disk/disk_image.h"

#include "core/path.h"

#include <string.h>

const DiskFormat disk_format_fdi = { "FDI", "*.fdi", disk_open_fdi, disk_save_fdi };
const DiskFormat disk_format_udi = { "UDI", "*.udi", disk_open_udi, disk_save_udi };
const DiskFormat disk_format_td0 = { "TD0", "*.td0", disk_open_td0, disk_save_td0 };
const DiskFormat disk_format_dsk = { "DSK", "*.dsk", disk_open_dsk, disk_save_dsk };

const DiskFormat *disk_format_of(const DiskFormat *const *formats, size_t count, const char *name)
{
    size_t i;
    for (i = 0; i < count; i++) {
        if (core_path_match(core_str_from_cstr(formats[i]->pattern), core_str_from_cstr(name),
                            true)) {
            return formats[i];
        }
    }
    return NULL;
}

CoreStatus disk_open(Disk *disk, const DiskFormat *format, const uint8_t *data, size_t size,
                     CoreError *error)
{
    CoreStatus status;
    memset(disk, 0, sizeof *disk);
    status = format->open(disk, data, size, error);
    if (status != CORE_STATUS_OK) {
        disk_free(disk);
    } else {
        disk->modified = false;
    }
    return status;
}

CoreStatus disk_save(const Disk *disk, const DiskFormat *format, uint8_t **out, size_t *size,
                     CoreError *error)
{
    return format->save(disk, out, size, error);
}
