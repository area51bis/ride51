/*
 * emu/front/emu_save.c - A cartridge's battery RAM kept beside the
 * emulator (see emu_front.h).
 */
#include "emu/front/emu_front.h"

#include "app/dirs.h"
#include "core/alloc.h"
#include "core/path.h"
#include "plat/fs.h"

#include <string.h>

bool emu_save_path(const char *program, const char *base, const char *extension,
                   CoreStrBuf *out, CoreError *err)
{
    CoreStr name = core_str_from_cstr(base);
    CoreStr ext = core_path_extension(name);
    if (app_dir(APP_DIR_CONFIG, program, out, err) != CORE_STATUS_OK) {
        return false;
    }
    core_path_append(out, CORE_STR_LIT("saves"));
    core_path_append(out, core_str_make(name.ptr, name.len - (ext.len > 0 ? ext.len + 1u : 0u)));
    core_strbuf_append_cstr(out, extension);
    return true;
}

bool emu_save_write(const char *path, const uint8_t *bytes, size_t size, CoreError *err)
{
    CoreStrBuf folder;
    CoreStatus status;
    core_strbuf_init(&folder);
    core_strbuf_append_str(&folder, core_path_parent(core_str_from_cstr(path)));
    status = plat_dir_create_all(core_strbuf_cstr(&folder), err);
    core_strbuf_fini(&folder);
    return status == CORE_STATUS_OK &&
           plat_file_write_atomic(path, bytes, size, err) == CORE_STATUS_OK;
}

bool emu_save_read(const char *path, uint8_t *out, size_t size, bool *found, CoreError *err)
{
    char *data = NULL;
    size_t got = 0;
    CoreStatus status = plat_file_read_all(path, &data, &got, err);
    bool ok = true;
    *found = status == CORE_STATUS_OK;
    if (status == CORE_STATUS_OK && got != size) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: %zu bytes, not the cartridge's %zu",
                       path, got, size);
        ok = false;
    } else if (status == CORE_STATUS_OK) {
        memcpy(out, data, size);
    } else if (status != CORE_STATUS_NOT_FOUND) {
        ok = false;
    }
    core_free(data);
    return ok;
}
