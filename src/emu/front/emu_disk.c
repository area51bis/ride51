/*
 * emu/front/emu_disk.c - Disks written to their files (see emu_front.h).
 */
#include "emu/front/emu_front.h"

#include "core/alloc.h"
#include "core/str.h"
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

/* The disk saved at `path`, of the format its name gives. */
static bool write_disk(const EmuDiskFiles *files, unsigned drive, Disk *disk, const char *path,
                       CoreError *err)
{
    const DiskFormat *format = files->format_of(path);
    bool ok;
    if (format == NULL) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "not a disk image %s", files->formats);
        ok = false;
    } else {
        ok = emu_disk_save(disk, format, path, err);
    }
    if (!ok) {
        CoreError why = *err;
        core_error_set(err, why.code, "drive %c's disk, %s: %s", 'A' + drive, path,
                       why.message);
    }
    return ok;
}

bool emu_disk_save_as(EmuDiskFiles *files, unsigned drive, Disk *disk, const char *path,
                      CoreError *err)
{
    if (disk == NULL || !disk_present(disk)) {
        core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "drive %c has no disk", 'A' + drive);
        return false;
    }
    if (!write_disk(files, drive, disk, path, err)) {
        return false;
    }
    emu_disk_set_file(files, drive, path);
    return true;
}

bool emu_disk_flush(EmuDiskFiles *files, unsigned drive, Disk *disk, CoreError *err)
{
    if (disk == NULL || !disk_present(disk) || !disk->modified || files->path[drive] == NULL) {
        return true;
    }
    return write_disk(files, drive, disk, files->path[drive], err);
}

void emu_disk_set_file(EmuDiskFiles *files, unsigned drive, const char *path)
{
    core_free(files->path[drive]);
    files->path[drive] = path != NULL ? core_str_dup(path) : NULL;
}

void emu_disk_files_close(EmuDiskFiles *files)
{
    unsigned i;
    for (i = 0; i < EMU_DISK_DRIVES; i++) {
        emu_disk_set_file(files, i, NULL);
    }
}
