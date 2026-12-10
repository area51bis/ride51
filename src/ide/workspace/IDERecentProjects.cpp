#include "ide/workspace/IDERecentProjects.h"

#include "app/config_store.h"
#include "core/arena.h"
#include "plat/fs.h"

#include <string.h>

static const int  FORMAT = 1;
static const char KEY[] = "recent";

void IDERecentProjects::setFile(const char *path)
{
    AppConfigSpec        spec;
    CoreArena            arena;
    const CoreJsonValue *root = NULL, *list;

    _path.set(path);
    _files.clear();
    if (_path.empty()) {
        return;
    }
    memset(&spec, 0, sizeof spec);
    spec.path = path;
    spec.current_format = FORMAT;
    core_arena_init(&arena, 0);
    if (app_config_load(&spec, &arena, &root, NULL) == APP_CONFIG_LOADED) {
        list = core_json_object_get(root, KEY);
        for (size_t i = 0; list != NULL && list->type == CORE_JSON_ARRAY &&
                           i < list->as.array.count && _files.count() < MAX_PROJECTS;
             i++) {
            const CoreJsonValue *v = list->as.array.items[i];
            if (v->type == CORE_JSON_STRING && _files.find(v->as.string.ptr) < 0) {
                _files.add(v->as.string.ptr);
            }
        }
    }
    core_arena_fini(&arena);
}

void IDERecentProjects::add(const char *file)
{
    if (_files.putFirst(file, MAX_PROJECTS)) {
        write();
    }
}

bool IDERecentProjects::exists(int index) const
{
    PlatFileInfo info;
    return plat_file_info(_files.at(index).cStr(), &info, NULL) == CORE_STATUS_OK && !info.is_dir;
}

void IDERecentProjects::writeMembers(CoreJsonWriter *w, void *user)
{
    const IDERecentProjects *self = (const IDERecentProjects *)user;
    core_json_write_key(w, core_str_from_cstr(KEY));
    core_json_write_begin_array(w);
    for (int i = 0; i < self->_files.count(); i++) {
        core_json_write_string(w, core_str_make(self->_files.at(i).cStr(),
                                                self->_files.at(i).length()));
    }
    core_json_write_end_array(w);
}

/* The list is the user's state, not worth an error: a place that cannot be written keeps none. */
void IDERecentProjects::write() const
{
    AppConfigSpec spec;
    if (_path.empty()) {
        return;
    }
    memset(&spec, 0, sizeof spec);
    spec.path = _path.cStr();
    spec.current_format = FORMAT;
    app_config_save(&spec, writeMembers, (void *)this, NULL);
}
