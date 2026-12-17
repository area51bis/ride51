#include "app/dirs.h"

#include "core/alloc.h"
#include "core/path.h"
#include "font/faces.h"
#include "plat/fs.h"

#include <stdio.h>

typedef struct AppDirInfo {
    const char *subdir;    /* NULL: the program directory itself */
    bool        per_app;   /* followed by the program's name */
} AppDirInfo;

static const AppDirInfo g_dirs[APP_DIR_COUNT] = {
#define APP_DIR_INFO(name, subdir, per_app) { subdir, per_app },
    APP_DIR_LIST(APP_DIR_INFO)
#undef APP_DIR_INFO
};

static char g_config[1024];   /* app_dir_set_config's; "" none */

void app_dir_set_config(const char *path)
{
    snprintf(g_config, sizeof g_config, "%s", path != NULL ? path : "");
}

CoreStatus app_dir(AppDir which, const char *app_name, CoreStrBuf *out, CoreError *err)
{
    CoreStatus status;
    CoreStr    parent;

    if ((unsigned)which >= APP_DIR_COUNT) {
        return core_error_set(err, CORE_STATUS_INVALID_ARGUMENT, "unknown directory %d",
                              (int)which);
    }
    if (g_dirs[which].per_app && (app_name == NULL || app_name[0] == '\0')) {
        return core_error_set(err, CORE_STATUS_INVALID_ARGUMENT,
                              "this directory needs the program's name");
    }
    if (which == APP_DIR_CONFIG && g_config[0] != '\0') {
        core_strbuf_clear(out);
        core_strbuf_append_cstr(out, g_config);
        core_path_append(out, core_str_from_cstr(app_name));
        return CORE_STATUS_OK;
    }
    status = plat_program_path(out, err);
    if (status != CORE_STATUS_OK) {
        return status;
    }
    parent = core_path_parent(core_strbuf_view(out));
    core_strbuf_truncate(out, parent.len);
    if (g_dirs[which].subdir) {
        core_path_append(out, core_str_from_cstr(g_dirs[which].subdir));
    }
    if (g_dirs[which].per_app) {
        core_path_append(out, core_str_from_cstr(app_name));
    }
    return CORE_STATUS_OK;
}

CoreStatus app_dir_read(AppDir which, const char *name, char **data, size_t *size,
                        CoreError *err)
{
    CoreStrBuf path;
    CoreStatus status;
    core_strbuf_init(&path);
    status = app_dir(which, NULL, &path, err);
    if (status == CORE_STATUS_OK) {
        core_path_append(&path, core_str_from_cstr(name));
        status = plat_file_read_all(core_strbuf_cstr(&path), data, size, err);
    }
    core_strbuf_fini(&path);
    return status;
}

CoreStatus app_fonts_load(CoreError *err)
{
    int        face;
    CoreStatus status = CORE_STATUS_OK;
    for (face = 0; face < FONT_FACE_COUNT && status == CORE_STATUS_OK; face++) {
        char  *data = NULL;
        size_t size = 0;
        if (font_face_loaded((FontFace)face)) {
            continue;
        }
        status = app_dir_read(APP_DIR_FONTS, font_face_file((FontFace)face), &data, &size, err);
        if (status == CORE_STATUS_OK) {
            status = font_face_load((FontFace)face, (const uint8_t *)data, size, err);
        }
        core_free(data);
    }
    return status;
}
