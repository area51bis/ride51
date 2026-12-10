#include "ide/config/IDESettingsMigration.h"

#include <stdio.h>
#include <string.h>

/* The settings of format 1 that became build.libraries' items, and the library each named. */
static const struct {
    const char *key;
    const char *library;
} OLD_LIBRARIES[] = {
    { "dos.allegro", "allegro" },
    { "dos.jgmod", "jgmod" },
    { "dos.mikmod", "mikmod" },
};

static const char LIBRARIES[] = "build.libraries";

/* The library an old key names, or NULL. */
static const char *oldLibrary(CoreStr key)
{
    for (size_t i = 0; i < CORE_ARRAY_COUNT(OLD_LIBRARIES); i++) {
        if (core_str_eq_cstr(key, OLD_LIBRARIES[i].key)) {
            return OLD_LIBRARIES[i].library;
        }
    }
    return NULL;
}

static CoreJsonValue *stringValue(CoreArena *arena, const char *text, const CoreJsonValue *at)
{
    CoreJsonValue *v = CORE_ARENA_NEW(arena, CoreJsonValue);
    v->type = CORE_JSON_STRING;
    v->line = at->line;
    v->column = at->column;
    v->as.string.ptr = core_arena_strndup(arena, text, strlen(text));
    v->as.string.len = strlen(text);
    return v;
}

/* `object`'s members, the old keys gone and their libraries items of build.libraries (after
 * the items it had). */
static void migrateObject(CoreArena *arena, CoreJsonValue *object)
{
    CoreJsonValue  *items[CORE_ARRAY_COUNT(OLD_LIBRARIES)];
    CoreJsonValue  *list = NULL;
    size_t          added = 0, kept = 0;
    CoreJsonMember *members = object->as.object.members;
    for (size_t i = 0; i < object->as.object.count; i++) {
        const char    *library = oldLibrary(members[i].key);
        CoreJsonValue *v = members[i].value;
        if (library == NULL) {
            members[kept++] = members[i];
            continue;
        }
        if (v->type == CORE_JSON_STRING && strcmp(v->as.string.ptr, "none") != 0) {
            char item[64];
            snprintf(item, sizeof item, "%s%s", library,
                     strcmp(v->as.string.ptr, "debug") == 0 ? ":debug" : "");
            items[added++] = stringValue(arena, item, v);
        }
    }
    object->as.object.count = kept;
    if (added == 0) {
        return;
    }
    for (size_t i = 0; i < kept; i++) {
        if (core_str_eq_cstr(members[i].key, LIBRARIES) &&
            members[i].value->type == CORE_JSON_ARRAY) {
            list = members[i].value;
        }
    }
    if (list == NULL) {   /* a new member: the arena's copy has room for none, so a new array */
        CoreJsonMember *grown = CORE_ARENA_NEW_ARRAY(arena, CoreJsonMember, kept + 1);
        memcpy(grown, members, kept * sizeof(CoreJsonMember));
        list = CORE_ARENA_NEW(arena, CoreJsonValue);
        list->type = CORE_JSON_ARRAY;
        list->line = items[0]->line;
        list->column = items[0]->column;
        grown[kept].key.ptr = core_arena_strndup(arena, LIBRARIES, strlen(LIBRARIES));
        grown[kept].key.len = strlen(LIBRARIES);
        grown[kept].value = list;
        object->as.object.members = grown;
        object->as.object.count = kept + 1;
    }
    {
        CoreJsonValue **all = CORE_ARENA_NEW_ARRAY(arena, CoreJsonValue *,
                                                   list->as.array.count + added);
        if (list->as.array.count > 0) {
            memcpy(all, list->as.array.items, list->as.array.count * sizeof(CoreJsonValue *));
        }
        for (size_t i = 0; i < added; i++) {
            all[list->as.array.count + i] = items[i];
        }
        list->as.array.items = all;
        list->as.array.count += added;
    }
}

/* Migrates every object below `v` (a copy of the caller's). */
static void migrateTree(CoreArena *arena, CoreJsonValue *v)
{
    if (v->type == CORE_JSON_ARRAY) {
        for (size_t i = 0; i < v->as.array.count; i++) {
            migrateTree(arena, v->as.array.items[i]);
        }
    } else if (v->type == CORE_JSON_OBJECT) {
        migrateObject(arena, v);
        for (size_t i = 0; i < v->as.object.count; i++) {
            migrateTree(arena, v->as.object.members[i].value);
        }
    }
}

CoreJsonValue *IDESettingsMigration::librariesToList(CoreArena *arena,
                                                     const CoreJsonValue *document)
{
    CoreJsonValue *copy = core_json_copy(arena, document);
    migrateTree(arena, copy);
    return copy;
}
