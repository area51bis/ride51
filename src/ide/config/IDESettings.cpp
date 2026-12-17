#include "ide/config/IDESettings.h"

#include <string.h>

/* Settings are small: a layer's arena grows by little blocks. */
#define LAYER_BLOCK 4096u

/* ---- A layer ---------------------------------------------------------------- */

struct IDESettingsLayer::Member {
    const char    *key;
    CoreJsonValue *value;
};

IDESettingsLayer::IDESettingsLayer() : _dropped(0)
{
    core_arena_init(&_arena, LAYER_BLOCK);
    core_array_init(&_members, sizeof(Member));
}

IDESettingsLayer::~IDESettingsLayer()
{
    core_array_fini(&_members);
    core_arena_fini(&_arena);
}

void IDESettingsLayer::clear()
{
    core_array_clear(&_members);
    core_arena_fini(&_arena);
    core_arena_init(&_arena, LAYER_BLOCK);
    _dropped = 0;
}

const char *IDESettingsLayer::key(int index) const
{
    return CORE_ARRAY_AT(&_members, Member, index)->key;
}

const CoreJsonValue &IDESettingsLayer::value(int index) const
{
    return *CORE_ARRAY_AT(&_members, Member, index)->value;
}

const CoreJsonValue *IDESettingsLayer::find(const char *key) const
{
    int i;
    for (i = 0; i < count(); i++) {
        if (strcmp(this->key(i), key) == 0) {
            return &value(i);
        }
    }
    return NULL;
}

void IDESettingsLayer::read(const CoreJsonValue &object)
{
    size_t i;
    clear();
    for (i = 0; object.type == CORE_JSON_OBJECT && i < object.as.object.count; i++) {
        const CoreJsonMember &m = object.as.object.members[i];
        Member *added = (Member *)core_array_push(&_members);
        added->key = core_arena_strndup(&_arena, m.key.ptr, m.key.len);
        added->value = core_json_copy(&_arena, m.value);
    }
}

void IDESettingsLayer::write(CoreJsonWriter *w) const
{
    int i;
    core_json_write_begin_object(w);
    for (i = 0; i < count(); i++) {
        core_json_write_key(w, core_str_from_cstr(key(i)));
        core_json_write_value(w, &value(i));
    }
    core_json_write_end_object(w);
}

void IDESettingsLayer::assign(const IDESettingsLayer &other)
{
    int i;
    if (&other == this) {
        return;
    }
    clear();
    for (i = 0; i < other.count(); i++) {
        set(other.key(i), other.value(i));
    }
    _source = other._source;
}

/* The compact JSON of `value`, appended. */
static void appendJson(CoreStrBuf *out, const CoreJsonValue &value)
{
    CoreJsonWriter w;
    core_json_writer_init(&w, out, 0);
    core_json_write_value(&w, &value);
}

bool IDESettingsLayer::equals(const IDESettingsLayer &other) const
{
    CoreStrBuf a, b;
    int        i;
    bool       same = count() == other.count();

    core_strbuf_init(&a);
    core_strbuf_init(&b);
    for (i = 0; i < count() && same; i++) {
        core_strbuf_clear(&a);
        core_strbuf_clear(&b);
        appendJson(&a, value(i));
        appendJson(&b, other.value(i));
        same = strcmp(key(i), other.key(i)) == 0 && strcmp(a.data, b.data) == 0;
    }
    core_strbuf_fini(&a);
    core_strbuf_fini(&b);
    return same;
}

void IDESettingsLayer::set(const char *key, const CoreJsonValue &value)
{
    CoreJsonValue *copy = core_json_copy(&_arena, &value);
    int            i;

    for (i = 0; i < count(); i++) {
        Member *m = CORE_ARRAY_AT(&_members, Member, i);
        if (strcmp(m->key, key) == 0) {
            m->value = copy;
            _dropped++;
            compact();
            return;
        }
    }
    {
        Member *added = (Member *)core_array_push(&_members);
        added->key = core_arena_strndup(&_arena, key, strlen(key));
        added->value = copy;
    }
}

void IDESettingsLayer::setJson(const char *key, const CoreStrBuf &json)
{
    CoreArena            arena;
    const CoreJsonValue *value;
    core_arena_init(&arena, 0);
    value = core_json_parse(&arena, json.data, json.len, NULL, NULL);
    CORE_ASSERT(value != NULL);
    set(key, *value);
    core_arena_fini(&arena);
}

void IDESettingsLayer::setString(const char *key, const char *text)
{
    CoreStrBuf     json;
    CoreJsonWriter w;
    core_strbuf_init(&json);
    core_json_writer_init(&w, &json, 0);
    core_json_write_string(&w, core_str_from_cstr(text));
    setJson(key, json);
    core_strbuf_fini(&json);
}

void IDESettingsLayer::setFlag(const char *key, bool flag)
{
    CoreStrBuf json;
    core_strbuf_init(&json);
    core_strbuf_append_cstr(&json, flag ? "true" : "false");
    setJson(key, json);
    core_strbuf_fini(&json);
}

void IDESettingsLayer::setList(const char *key, const UIStringList &items)
{
    CoreStrBuf     json;
    CoreJsonWriter w;
    int            i;
    core_strbuf_init(&json);
    core_json_writer_init(&w, &json, 0);
    core_json_write_begin_array(&w);
    for (i = 0; i < items.count(); i++) {
        core_json_write_string(&w, core_str_make(items.at(i).cStr(), items.at(i).length()));
    }
    core_json_write_end_array(&w);
    setJson(key, json);
    core_strbuf_fini(&json);
}

void IDESettingsLayer::setNumber(const char *key, long number)
{
    CoreStrBuf json;
    core_strbuf_init(&json);
    core_strbuf_append_fmt(&json, "%ld", number);
    setJson(key, json);
    core_strbuf_fini(&json);
}

bool IDESettingsLayer::remove(const char *key)
{
    int i;
    for (i = 0; i < count(); i++) {
        if (strcmp(this->key(i), key) == 0) {
            core_array_remove(&_members, (size_t)i);
            _dropped++;
            compact();
            return true;
        }
    }
    return false;
}

/* Rebuilds the arena once more members were dropped than are kept, so
 * editing a setting again and again does not grow the layer forever. */
void IDESettingsLayer::compact()
{
    CoreArena fresh;
    int       i;

    if (_dropped <= (size_t)count()) {
        return;
    }
    core_arena_init(&fresh, LAYER_BLOCK);
    for (i = 0; i < count(); i++) {
        Member *m = CORE_ARRAY_AT(&_members, Member, i);
        m->key = core_arena_strndup(&fresh, m->key, strlen(m->key));
        m->value = core_json_copy(&fresh, m->value);
    }
    core_arena_fini(&_arena);
    _arena = fresh;
    _dropped = 0;
}

/* ---- Resolution ------------------------------------------------------------- */

struct IDEResolvedConfig::Entry {
    const IDESettingInfo *info;
    const CoreJsonValue  *value;   /* NULL: the setting is not resolved (another platform's,
                                    * or of the other kind: an editor's, a build's) */
    int                   origin;
};

static const char *const ORIGIN_NAMES[IDE_ORIGIN_COUNT] = {
    "default", "platform", "project", "build configuration", "target",
    "target's build configuration", "run configuration",
};

IDEResolvedConfig::IDEResolvedConfig()
    : _entries(new Entry[IDESettingsSchema::count()]), _use(IDE_USE_BUILD), _editorOrigins(0),
      _everyTarget(0)
{
    int i;
    core_arena_init(&_arena, LAYER_BLOCK);
    for (i = 0; i < IDESettingsSchema::count(); i++) {
        _entries[i].info = &IDESettingsSchema::at(i);
        _entries[i].value = NULL;
        _entries[i].origin = IDE_ORIGIN_DEFAULT;
    }
}

IDEResolvedConfig::~IDEResolvedConfig()
{
    delete[] _entries;
    core_arena_fini(&_arena);
}

const char *IDEResolvedConfig::originName(IDESettingOrigin origin)
{
    return ORIGIN_NAMES[origin];
}

void IDEResolvedConfig::start(const char *platform, IDESettingUse use, unsigned editorOrigins)
{
    int i;

    core_arena_fini(&_arena);
    core_arena_init(&_arena, LAYER_BLOCK);
    _platform.set(platform);
    _shared.clear();
    _problems.clear();
    _use = use;
    _editorOrigins = editorOrigins;
    for (i = 0; i < IDESettingsSchema::count(); i++) {
        Entry &e = _entries[i];
        bool   resolved = IDESettingsSchema::useOf(e.info->category) == use &&
                        IDESettingsSchema::appliesTo(*e.info, platform);
        e.value = resolved ? IDESettingsSchema::defaultValue(*e.info, platform, &_arena) : NULL;
        e.origin = IDE_ORIGIN_DEFAULT;
    }
}

void IDEResolvedConfig::resolve(const char *platform,
                                const IDESettingsLayer *const layers[IDE_ORIGIN_COUNT],
                                const UIStringList *shared)
{
    int i;
    start(platform, IDE_USE_BUILD, 0);
    if (shared) {
        _shared.assign(*shared);
    }
    for (i = IDE_ORIGIN_PLATFORM; i < IDE_ORIGIN_COUNT; i++) {
        if (layers[i]) {
            take(*layers[i], i);
        }
    }
}

void IDEResolvedConfig::resolveEditor(const IDESettingsLayer *const *layers, int count,
                                      unsigned editorOrigins)
{
    int i;
    start("", IDE_USE_EDITOR, editorOrigins);
    for (i = 1; i < count; i++) {
        if (layers[i]) {
            take(*layers[i], i);
        }
    }
}

void IDEResolvedConfig::resolveResource(const char *platform,
                                        const IDESettingsLayer *const *layers, int count,
                                        unsigned everyTarget, const UIStringList *shared)
{
    int i;
    start(platform, IDE_USE_RESOURCE, 0);
    _everyTarget = everyTarget;
    if (shared) {
        _shared.assign(*shared);
    }
    for (i = 1; i < count; i++) {
        if (layers[i]) {
            take(*layers[i], i);
        }
    }
}

/* Whether the list `list` has the string `item`. */
static bool hasItem(const CoreJsonValue &list, const CoreJsonValue &item)
{
    size_t i;
    for (i = 0; i < list.as.array.count; i++) {
        if (core_str_eq(list.as.array.items[i]->as.string, item.as.string)) {
            return true;
        }
    }
    return false;
}

/* The list `below` with the items of `added` it does not have yet, after it, in `arena`. */
static CoreJsonValue *appended(CoreArena *arena, const CoreJsonValue &below,
                               const CoreJsonValue &added)
{
    CoreJsonValue *list = CORE_ARENA_NEW(arena, CoreJsonValue);
    size_t         i, n = below.as.array.count;

    *list = added;   /* its type and place */
    list->as.array.items =
        CORE_ARENA_NEW_ARRAY(arena, CoreJsonValue *, n + added.as.array.count);
    for (i = 0; i < n; i++) {
        list->as.array.items[i] = below.as.array.items[i];
    }
    list->as.array.count = n;
    for (i = 0; i < added.as.array.count; i++) {
        if (!hasItem(*list, *added.as.array.items[i])) {
            list->as.array.items[list->as.array.count++] =
                core_json_copy(arena, added.as.array.items[i]);
        }
    }
    return list;
}

/* Whether the layer of `origin` is one every target shares (the editor's: none). */
bool IDEResolvedConfig::sharedLayer(int origin) const
{
    return _use == IDE_USE_RESOURCE ? origin >= 1 && origin < 32 && (_everyTarget & (1u << origin))
           : _use == IDE_USE_BUILD
               ? origin == IDE_ORIGIN_PROJECT || origin == IDE_ORIGIN_CONFIG ||
                     origin == IDE_ORIGIN_RUN
               : false;
}

/* Whether a key of another platform, `info`'s, comes from a layer every target shares
 * (`origin`) and belongs to the platform of another of the project's targets. */
bool IDEResolvedConfig::sharedKey(const IDESettingInfo &info, int origin) const
{
    return sharedLayer(origin) && info.platform && _shared.find(info.platform) >= 0;
}

/* Whether a value not this platform's (a choice of others: an image's Type "background", the
 * SNES's) comes from a layer every target shares and is that of another of the project's
 * targets' platform. */
bool IDEResolvedConfig::sharedValue(const IDESettingInfo &info, int origin,
                                    const CoreJsonValue &value) const
{
    int i;
    for (i = 0; sharedLayer(origin) && i < _shared.count(); i++) {
        if (IDESettingsSchema::check(info, _shared.at(i).cStr(), value, NULL)) {
            return true;
        }
    }
    return false;
}

bool IDEResolvedConfig::refused(const IDESettingInfo *info, const char *key, int origin,
                                CoreStrBuf *why) const
{
    if (!info) {
        core_strbuf_append_fmt(why, "unknown setting %s (kept, not used)", key);
    } else if (IDESettingsSchema::useOf(info->category) != _use) {
        /* by what is resolved and what the key is for */
        static const char *const WRONG[IDE_USE_COUNT][IDE_USE_COUNT] = {
            { NULL, "%s is the editor's: Settings, Code Style (not used)",
              "%s is a resource's: its Properties (not used)" },
            { "%s is not an editor's setting (not used)", NULL,
              "%s is not an editor's setting (not used)" },
            { "%s is not a resource's property (not used)",
              "%s is not a resource's property (not used)", NULL },
        };
        core_strbuf_append_fmt(why, WRONG[_use][IDESettingsSchema::useOf(info->category)], key);
    } else if (!IDESettingsSchema::appliesTo(*info, _platform.cStr())) {
        if (sharedKey(*info, origin)) {
            return true;   /* another target's: not used here, and nothing wrong */
        }
        core_strbuf_append_fmt(why, "%s is a setting of other platforms (not used)", key);
    } else if (_use == IDE_USE_BUILD && origin == IDE_ORIGIN_RUN &&
               !IDESettingsSchema::isRunKey(key)) {
        core_strbuf_append_fmt(why, "a run configuration cannot give %s (not used)", key);
    } else if (_use == IDE_USE_EDITOR && info->category == IDE_CATEGORY_EDITOR &&
               (_editorOrigins & (1u << origin)) == 0) {
        core_strbuf_append_fmt(why,
                               "%s is the IDE's own (Settings ▸ Editor), not a code style's "
                               "(not used)",
                               key);
    }
    return why->len > 0;
}

/* Takes what `layer` gives that it may give (a list after the layers' below). */
void IDEResolvedConfig::take(const IDESettingsLayer &layer, int origin)
{
    CoreStrBuf why;
    CoreError  err;
    int        i;

    core_strbuf_init(&why);
    for (i = 0; i < layer.count(); i++) {
        const char           *key = layer.key(i);
        const CoreJsonValue  &value = layer.value(i);
        int                   index = IDESettingsSchema::indexOf(key);
        const IDESettingInfo *info = index >= 0 ? &IDESettingsSchema::at(index) : NULL;
        Entry                *e = index >= 0 ? &_entries[index] : NULL;

        core_strbuf_clear(&why);
        if (refused(info, key, origin, &why)) {
            /* told below */
        } else if (!IDESettingsSchema::check(*info, _platform.cStr(), value, &err)) {
            if (!sharedValue(*info, origin, value)) {   /* (another target's: nothing wrong) */
                core_strbuf_append_fmt(&why, "%s (not used)", err.message);
            }
        } else {
            e->value = IDESettingsSchema::isList(info->type) && e->value
                           ? appended(&_arena, *e->value, value)
                           : core_json_copy(&_arena, &value);
            e->origin = origin;
        }
        if (why.len > 0) {
            problem(layer, value, why.data);
        }
    }
    core_strbuf_fini(&why);
}

void IDEResolvedConfig::problem(const IDESettingsLayer &layer, const CoreJsonValue &at,
                                const char *why)
{
    CoreStrBuf text;
    core_strbuf_init(&text);
    if (layer.source().length() > 0) {
        core_strbuf_append_fmt(&text, "%s:%u:%u: ", layer.source().cStr(), (unsigned)at.line,
                               (unsigned)at.column);
    }
    core_strbuf_append_cstr(&text, why);
    _problems.add(text.data);
    core_strbuf_fini(&text);
}

const IDEResolvedConfig::Entry *IDEResolvedConfig::entry(const char *key) const
{
    int index = IDESettingsSchema::indexOf(key);
    return index >= 0 ? &_entries[index] : NULL;
}

const CoreJsonValue *IDEResolvedConfig::value(const char *key) const
{
    const Entry *e = entry(key);
    return e ? e->value : NULL;
}

int IDEResolvedConfig::origin(const char *key) const
{
    const Entry *e = entry(key);
    return e ? e->origin : IDE_ORIGIN_DEFAULT;
}

const char *IDEResolvedConfig::string(const char *key) const
{
    const CoreJsonValue *v = value(key);
    CORE_ASSERT(!v || v->type == CORE_JSON_STRING);
    return v ? v->as.string.ptr : "";
}

bool IDEResolvedConfig::flag(const char *key) const
{
    const CoreJsonValue *v = value(key);
    CORE_ASSERT(!v || v->type == CORE_JSON_BOOL);
    return v && v->as.boolean;
}

int IDEResolvedConfig::number(const char *key) const
{
    const CoreJsonValue *v = value(key);
    CORE_ASSERT(!v || v->type == CORE_JSON_NUMBER);
    return v ? (int)v->as.number.integer : 0;
}

void IDEResolvedConfig::list(const char *key, UIStringList *out) const
{
    const CoreJsonValue *v = value(key);
    size_t i;
    CORE_ASSERT(!v || v->type == CORE_JSON_ARRAY);
    for (i = 0; v && i < v->as.array.count; i++) {
        out->add(v->as.array.items[i]->as.string.ptr);
    }
}
