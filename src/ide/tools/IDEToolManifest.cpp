#include "ide/tools/IDEToolManifest.h"

#include "core/alloc.h"
#include "core/arena.h"
#include "core/json.h"
#include "core/path.h"
#include "ide/tools/IDETools.h"
#include "plat/fs.h"

#include <string.h>

static void manifestPath(const char *toolDir, CoreStrBuf *out)
{
    core_strbuf_append_cstr(out, toolDir);
    core_path_append(out, CORE_STR_LIT(IDE_TOOL_MANIFEST));
}

bool IDEToolManifest::safePath(const char *path)
{
    const char *part = path;
    const char *p;
    if (!path[0]) {
        return false;
    }
    for (p = path;; p++) {
        if (*p == '/' || *p == 0) {
            size_t len = (size_t)(p - part);
            if (len == 0 || (len == 1 && part[0] == '.') ||
                (len == 2 && part[0] == '.' && part[1] == '.')) {
                return false;
            }
            if (*p == 0) {
                return true;
            }
            part = p + 1;
        } else if (*p == '\\' || *p == ':' || (unsigned char)*p < 0x20) {
            return false;
        }
    }
}

static bool readList(const CoreJsonValue *root, const char *key, UIStringList *out)
{
    const CoreJsonValue *list = core_json_object_get(root, key);
    size_t i;
    out->clear();
    if (!list || list->type != CORE_JSON_ARRAY) {
        return false;
    }
    for (i = 0; i < list->as.array.count; i++) {
        const CoreJsonValue *item = list->as.array.items[i];
        if (item->type != CORE_JSON_STRING || !IDEToolManifest::safePath(item->as.string.ptr)) {
            return false;
        }
        out->add(item->as.string.ptr);
    }
    return true;
}

static bool readString(const CoreJsonValue *root, const char *key, UIString *out)
{
    const CoreJsonValue *value = core_json_object_get(root, key);
    if (!value || value->type != CORE_JSON_STRING) {
        return false;
    }
    out->set(value->as.string.ptr, value->as.string.len);
    return true;
}

CoreStatus IDEToolManifest::read(const char *toolDir, CoreError *err)
{
    CoreStrBuf path;
    CoreArena arena;
    char *text = NULL;
    size_t size = 0;
    CoreStatus status;
    const CoreJsonValue *root;

    core_strbuf_init(&path);
    manifestPath(toolDir, &path);
    status = plat_file_read_all(core_strbuf_cstr(&path), &text, &size, err);
    if (status == CORE_STATUS_OK) {
        core_arena_init(&arena, 0);
        root = core_json_parse(&arena, text, size, NULL, err);
        if (!root) {
            status = CORE_STATUS_PARSE_ERROR;
        } else if (!readString(root, "id", &id) || !readString(root, "version", &version) ||
                   !readString(root, "sha256", &sha256) || !readList(root, "files", &files) ||
                   !readList(root, "dirs", &dirs)) {
            status = core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s: not a manifest of RIDE51",
                                    core_strbuf_cstr(&path));
        }
        core_arena_fini(&arena);
        core_free(text);
    }
    core_strbuf_fini(&path);
    return status;
}

static void writeList(CoreJsonWriter *w, const char *key, const UIStringList &list)
{
    int i;
    core_json_write_key(w, core_str_from_cstr(key));
    core_json_write_begin_array(w);
    for (i = 0; i < list.count(); i++) {
        core_json_write_string(w, core_str_from_cstr(list.at(i).cStr()));
    }
    core_json_write_end_array(w);
}

CoreStatus IDEToolManifest::write(const char *toolDir, CoreError *err) const
{
    CoreStrBuf text, path;
    CoreJsonWriter w;
    CoreStatus status;

    core_strbuf_init(&text);
    core_strbuf_init(&path);
    core_json_writer_init(&w, &text, 1);
    core_json_write_begin_object(&w);
    core_json_write_key(&w, CORE_STR_LIT("format"));
    core_json_write_integer(&w, 1);
    core_json_write_key(&w, CORE_STR_LIT("id"));
    core_json_write_string(&w, core_str_from_cstr(id.cStr()));
    core_json_write_key(&w, CORE_STR_LIT("version"));
    core_json_write_string(&w, core_str_from_cstr(version.cStr()));
    core_json_write_key(&w, CORE_STR_LIT("sha256"));
    core_json_write_string(&w, core_str_from_cstr(sha256.cStr()));
    writeList(&w, "files", files);
    writeList(&w, "dirs", dirs);
    core_json_write_end_object(&w);
    core_strbuf_append_char(&text, '\n');
    manifestPath(toolDir, &path);
    status = plat_file_write_atomic(core_strbuf_cstr(&path), text.data, text.len, err);
    core_strbuf_fini(&text);
    core_strbuf_fini(&path);
    return status;
}
