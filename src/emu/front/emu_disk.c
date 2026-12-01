/*
 * emu/front/emu_disk.c - A disk written to its file (see emu_front.h).
 */
#include "emu/front/emu_front.h"

#include "core/alloc.h"
#include "emu/disk/disk_image.h"
#include "plat/fs.h"

bool emu_disk_save(Disk *disk, const DiskFormat *format, const char *path, CoreError *err)
{
    uint8_t *image = NULL;
    size_t size = 0;
    bool ok = disk_save(disk, format, &image, &size, err) == CORE_STATUS_OK &&
              plat_file_write_atomic(path, image, size, err) == CORE_STATUS_OK;
    core_free(image);
    if (ok) {
        disk->modified = false;
    }
    return ok;
}
