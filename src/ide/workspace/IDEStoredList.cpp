#include "ide/workspace/IDEStoredList.h"

#include "app/config_store.h"
#include "core/arena.h"

#include <string.h>

static const int FORMAT = 1;

void IDEStoredList::setFile(const char *path)
{
    AppConfigSpec        spec;
    CoreArena            arena;
    const CoreJsonValue *root = NULL, *list;

    _path.set(path);
    _items.clear();
    if (_path.empty()) {
        return;
    }
    memset(&spec, 0, sizeof spec);
    spec.path = path;
    spec.current_format = FORMAT;
    core_arena_init(&arena, 0);
    if (app_config_load(&spec, &arena, &root, NULL) == APP_CONFIG_LOADED) {
        list = core_json_object_get(root, _key);
        for (size_t i = 0; list != NULL && list->type == CORE_JSON_ARRAY &&
                           i < list->as.array.count && (_max == 0 || _items.count() < _max);
             i++) {
            const CoreJsonValue *v = list->as.array.items[i];
            if (v->type == CORE_JSON_STRING && _items.find(v->as.string.ptr) < 0) {
                _items.add(v->as.string.ptr);
            }
        }
    }
    core_arena_fini(&arena);
}

void IDEStoredList::writeMembers(CoreJsonWriter *w, void *user)
{
    const IDEStoredList *self = (const IDEStoredList *)user;
    core_json_write_key(w, core_str_from_cstr(self->_key));
    core_json_write_begin_array(w);
    for (int i = 0; i < self->_items.count(); i++) {
        core_json_write_string(w, core_str_make(self->_items.at(i).cStr(),
                                                self->_items.at(i).length()));
    }
    core_json_write_end_array(w);
}

void IDEStoredList::save() const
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
