/*
 * emu/front/emu_archive.c - Files an emulator opens, also from ZIP archives (core/zip).
 */
#include "emu/front/emu_front.h"

#include <stdio.h>

#include "core/alloc.h"
#include "core/path.h"
#include "core/zip.h"
#include "plat/fs.h"

static bool openable_entry(const CoreZipEntry *e, EmuOpenableFn openable)
{
    return !e->is_dir && !core_str_starts_with(e->name, CORE_STR_LIT("__MACOSX/")) &&
           openable(core_path_filename(e->name));
}

/* The file of the archive named `entry` (NULL: the first the program opens). */
static bool find_entry(const CoreZip *zip, const char *entry, EmuOpenableFn openable,
                       CoreZipEntry *out, CoreError *err)
{
    size_t i;
    for (i = 0; i < zip->count; i++) {
        if (core_zip_entry(zip, i, out, err) != CORE_STATUS_OK) {
            return false;
        }
        if (entry != NULL ? core_str_eq_cstr(out->name, entry) : openable_entry(out, openable)) {
            return true;
        }
    }
    if (entry != NULL) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "%s: not in the archive", entry);
    } else {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "no snapshot, tape or disk in the archive");
    }
    return false;
}

bool emu_archive_files(const char *path, EmuOpenableFn openable, EmuFileFn fn, void *user,
                       CoreError *err)
{
    char *data = NULL;
    size_t size = 0, i, found = 0;
    CoreZip zip;
    bool ok = plat_file_read_all(path, &data, &size, err) == CORE_STATUS_OK &&
              core_zip_open(&zip, (const uint8_t *)data, size, err) == CORE_STATUS_OK;
    for (i = 0; ok && i < zip.count; i++) {
        CoreZipEntry e;
        ok = core_zip_entry(&zip, i, &e, err) == CORE_STATUS_OK;
        if (ok && openable_entry(&e, openable)) {
            char name[256];
            snprintf(name, sizeof name, "%.*s", (int)e.name.len, e.name.ptr);
            fn(user, name);
            found++;
        }
    }
    if (ok && found == 0) {
        ok = false;
        core_error_set(err, CORE_STATUS_NOT_FOUND,
                       "%s: no snapshot, tape or disk in the archive", path);
    }
    core_free(data);
    return ok;
}

bool emu_read_file(const char *path, const char *entry, EmuOpenableFn openable,
                   uint8_t **bytes, size_t *size, CoreStrBuf *name, bool *archived,
                   CoreError *err)
{
    char *data = NULL;
    size_t length = 0;
    bool ok = plat_file_read_all(path, &data, &length, err) == CORE_STATUS_OK;
    *archived = ok && core_zip_is_zip((const uint8_t *)data, length);
    if (*archived) {
        CoreZip zip;
        CoreZipEntry e;
        ok = core_zip_open(&zip, (const uint8_t *)data, length, err) == CORE_STATUS_OK &&
             find_entry(&zip, entry, openable, &e, err) &&
             core_zip_extract(&zip, &e, bytes, size, err) == CORE_STATUS_OK;
        if (ok) {
            core_strbuf_append_str(name, e.name);
        }
        core_free(data);
    } else if (ok) {
        *bytes = (uint8_t *)data;
        *size = length;
        core_strbuf_append_cstr(name, path);
    }
    return ok;
}
