/*
 * emu/front/emu_tape_file.c - A tape's file written back (see emu_front.h).
 */
#include "emu/front/emu_front.h"

#include "core/alloc.h"
#include "core/path.h"
#include "plat/fs.h"

#include <stdio.h>

void emu_tape_file_set(EmuTapeFile *file, const char *path, const char *name, bool writable)
{
    CoreStr file_name = name != NULL   ? core_str_from_cstr(name)
                        : path != NULL ? core_path_filename(core_str_from_cstr(path))
                                       : core_str_from_cstr("");
    char kept[sizeof file->name];   /* `name` may be file->name itself */
    snprintf(kept, sizeof kept, "%.*s", (int)file_name.len, file_name.ptr);
    emu_tape_file_close(file);
    snprintf(file->name, sizeof file->name, "%s", kept);
    file->path = writable && path != NULL ? core_str_dup(path) : NULL;
}

bool emu_tape_file_flush(const EmuTapeFile *file, const uint8_t *bytes, size_t size, bool saved,
                         CoreError *err)
{
    if (!saved || bytes == NULL || file->path == NULL) {
        return true;
    }
    return plat_file_write_atomic(file->path, bytes, size, err) == CORE_STATUS_OK;
}

bool emu_tape_file_save_as(EmuTapeFile *file, const char *path, const uint8_t *bytes,
                           size_t size, CoreError *err)
{
    if (plat_file_write_atomic(path, bytes != NULL ? bytes : (const uint8_t *)"", size, err) !=
        CORE_STATUS_OK) {
        return false;
    }
    emu_tape_file_set(file, path, NULL, true);
    return true;
}

void emu_tape_file_close(EmuTapeFile *file)
{
    core_free(file->path);
    file->path = NULL;
    file->name[0] = '\0';
}
