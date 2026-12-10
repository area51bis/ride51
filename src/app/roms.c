/*
 * app/roms.c - A ROM found by its SHA-1 (see roms.h).
 */
#include "app/roms.h"

#include "core/alloc.h"
#include "core/checksum.h"
#include "core/path.h"
#include "core/str.h"
#include "plat/fs.h"

typedef struct RomSearch {
    const char *dir;
    size_t      size;
    const char *sha1s;
    char       *found;      /* the bytes of the one that is, or NULL */
} RomSearch;

/* Whether file `name` is the ROM: its size first (a stat), then its bytes' SHA-1. */
static bool check_file(const char *name, bool is_dir, void *user)
{
    RomSearch *s = (RomSearch *)user;
    char sha1[2 * CORE_SHA1_SIZE + 1];
    PlatFileInfo info;
    CoreStrBuf path;
    char *data = NULL;
    size_t size = 0;
    if (is_dir) {
        return true;
    }
    core_strbuf_init(&path);
    core_strbuf_append_cstr(&path, s->dir);
    core_path_append(&path, core_str_from_cstr(name));
    if (plat_file_info(core_strbuf_cstr(&path), &info, NULL) == CORE_STATUS_OK &&
        info.size == s->size &&
        plat_file_read_all(core_strbuf_cstr(&path), &data, &size, NULL) == CORE_STATUS_OK &&
        size == s->size) {
        core_sha1_hex(data, size, sha1);
        if (core_sha1_listed(s->sha1s, sha1)) {
            s->found = data;
            data = NULL;
        }
    }
    core_free(data);
    core_strbuf_fini(&path);
    return s->found == NULL;
}

CoreStatus app_rom_find(const char *dir, size_t size, const char *sha1s, char **data,
                        CoreError *err)
{
    RomSearch s;
    s.dir = dir;
    s.size = size;
    s.sha1s = sha1s;
    s.found = NULL;
    *data = NULL;
    if (plat_dir_list(dir, check_file, &s, NULL) != CORE_STATUS_OK || s.found == NULL) {
        return core_error_set(err, CORE_STATUS_NOT_FOUND,
                              "not in %s (a file of %zu KB, SHA-1 %.40s)", dir, size / 1024u,
                              sha1s);
    }
    *data = s.found;
    return CORE_STATUS_OK;
}
