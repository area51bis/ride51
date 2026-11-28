#include "app/config_store.h"

#include "core/alloc.h"
#include "core/log.h"
#include "core/path.h"
#include "plat/fs.h"
#include "plat/time.h"

#include <string.h>

/* Moves a bad file aside as "<path>.corrupt-YYYYMMDD-HHMMSS[-N]" so the user
 * can inspect or repair it, and the next start does not trip over it again.
 * The suffix N keeps earlier backups from the same second. */
static void set_aside(const char *path)
{
    PlatDateTime dt;
    PlatFileInfo info;
    CoreStrBuf backup;
    CoreError err;
    size_t base_len;
    int n;

    plat_local_time(&dt);
    core_strbuf_init(&backup);
    core_strbuf_append_fmt(&backup, "%s.corrupt-%04d%02d%02d-%02d%02d%02d", path, dt.year, dt.month,
                           dt.day, dt.hour, dt.minute, dt.second);
    base_len = backup.len;
    for (n = 2; plat_file_info(backup.data, &info, NULL) == CORE_STATUS_OK; n++) {
        backup.len = base_len;
        core_strbuf_append_fmt(&backup, "-%d", n);
    }
    if (plat_file_rename(path, backup.data, &err) == CORE_STATUS_OK) {
        core_log_warn("config", "corrupt configuration kept as %s", backup.data);
    } else {
        core_log_error("config", "cannot set aside corrupt configuration: %s", err.message);
    }
    core_strbuf_fini(&backup);
}

/* Validates the envelope and reads the format number. */
static bool read_format(const CoreJsonValue *root, int64_t *format, CoreError *err)
{
    const CoreJsonValue *f;

    if (root->type != CORE_JSON_OBJECT) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "the document is not a JSON object");
        return false;
    }
    f = core_json_object_get(root, "format");
    if (!f || f->type != CORE_JSON_NUMBER || !f->as.number.is_integer || f->as.number.integer < 1) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "missing or invalid \"format\" member");
        return false;
    }
    *format = f->as.number.integer;
    return true;
}

static AppConfigLoadResult recovered(const AppConfigSpec *spec)
{
    if (spec->keep_invalid) {
        return APP_CONFIG_INVALID;
    }
    set_aside(spec->path);
    return APP_CONFIG_RECOVERED;
}

AppConfigLoadResult app_config_load(const AppConfigSpec *spec, CoreArena *arena,
                                    const CoreJsonValue **root, CoreError *err)
{
    static const CoreJsonParseOptions lenient = { true, true, 0 };
    const CoreJsonValue *doc;
    CoreError local;
    char *text = NULL;
    size_t size = 0;
    int64_t format = 0;
    CoreStatus st;

    *root = NULL;
    if (!err) {
        err = &local;
    }
    st = plat_file_read_all(spec->path, &text, &size, err);
    if (st == CORE_STATUS_NOT_FOUND) {
        return APP_CONFIG_DEFAULTS;
    }
    if (st != CORE_STATUS_OK) {
        return recovered(spec);
    }
    doc = core_json_parse(arena, text, size, &lenient, err);
    core_free(text);
    if (!doc || !read_format(doc, &format, err)) {
        return recovered(spec);
    }
    if (format > spec->current_format) {
        core_error_set(err, CORE_STATUS_UNSUPPORTED,
                       "written by a newer version (format %lld, this version reads up to %lld)",
                       (long long)format, (long long)spec->current_format);
        return APP_CONFIG_NEWER;
    }
    while (format < spec->current_format) {
        if (!spec->migrate) {
            core_error_set(err, CORE_STATUS_UNSUPPORTED, "no migration from format %lld",
                           (long long)format);
            return recovered(spec);
        }
        doc = spec->migrate(arena, doc, format, spec->user, err);
        if (!doc) {
            return recovered(spec);
        }
        format++;
        core_log_info("config", "%s migrated to format %lld", spec->path, (long long)format);
    }
    *root = doc;
    return APP_CONFIG_LOADED;
}

CoreStatus app_config_save(const AppConfigSpec *spec, AppConfigWriteFn write, void *user,
                           CoreError *err)
{
    CoreStrBuf text, dir;
    CoreJsonWriter w;
    CoreStatus st;

    core_strbuf_init(&dir);
    core_strbuf_append_str(&dir, core_path_parent(core_str_from_cstr(spec->path)));
    st = dir.len > 0 ? plat_dir_create_all(dir.data, err) : CORE_STATUS_OK;
    core_strbuf_fini(&dir);
    if (st != CORE_STATUS_OK) {
        return st;
    }

    core_strbuf_init(&text);
    core_json_writer_init(&w, &text, 2);
    core_json_write_begin_object(&w);
    core_json_write_key(&w, CORE_STR_LIT("format"));
    core_json_write_integer(&w, spec->current_format);
    write(&w, user);
    core_json_write_end_object(&w);
    core_strbuf_append_char(&text, '\n');
    st = plat_file_write_atomic(spec->path, text.data, text.len, err);
    core_strbuf_fini(&text);
    return st;
}
