#include "ide/config/IDEEditorLayers.h"

#include <string.h>

static const char SETTINGS_KEY[] = "settings";
static const char LANGUAGES_KEY[] = "languages";

/* The Editor category's settings come from the IDE's own layer only. */
static const unsigned EDITOR_ORIGINS = 1u << IDE_EDITOR_IDE;

static const char *const ORIGIN_NAMES[IDE_EDITOR_ORIGIN_COUNT] = {
    "default", "IDE", "IDE language", "project", "project language",
};

struct IDEEditorLayers::Language {
    UIString         id;
    IDESettingsLayer layer;
};

IDEEditorSettingsSource::~IDEEditorSettingsSource() {}

IDEEditorLayers::IDEEditorLayers()
{
    core_array_init(&_languages, sizeof(Language *));
}

IDEEditorLayers::~IDEEditorLayers()
{
    clear();
    core_array_fini(&_languages);
}

void IDEEditorLayers::clear()
{
    size_t i;
    for (i = 0; i < _languages.count; i++) {
        delete *CORE_ARRAY_AT(&_languages, Language *, i);
    }
    core_array_clear(&_languages);
    _settings.clear();
}

IDEEditorLayers::Language *IDEEditorLayers::find(const char *id) const
{
    size_t i;
    for (i = 0; i < _languages.count; i++) {
        Language *l = *CORE_ARRAY_AT(&_languages, Language *, i);
        if (l->id.equals(id)) {
            return l;
        }
    }
    return NULL;
}

IDESettingsLayer &IDEEditorLayers::language(const char *id)
{
    Language *l = find(id);
    if (!l) {
        l = new Language();
        l->id.set(id);
        l->layer.setSource(_source.cStr());
        core_array_append(&_languages, &l);
    }
    return l->layer;
}

const IDESettingsLayer *IDEEditorLayers::findLanguage(const char *id) const
{
    const Language *l = id ? find(id) : NULL;
    return l ? &l->layer : NULL;
}

void IDEEditorLayers::read(const CoreJsonValue *object, const char *source)
{
    const CoreJsonValue *settings = core_json_object_get(object, SETTINGS_KEY);
    const CoreJsonValue *languages = core_json_object_get(object, LANGUAGES_KEY);
    size_t               i;

    clear();
    _source.set(source);
    _settings.setSource(source);
    if (settings) {
        _settings.read(*settings);
    }
    for (i = 0; languages && languages->type == CORE_JSON_OBJECT &&
                i < languages->as.object.count;
         i++) {
        const CoreJsonMember &m = languages->as.object.members[i];
        language(m.key.ptr).read(*m.value);
    }
}

void IDEEditorLayers::write(CoreJsonWriter *w) const
{
    size_t i;
    bool   languages = false;

    core_json_write_begin_object(w);
    if (_settings.count() > 0) {
        core_json_write_key(w, core_str_from_cstr(SETTINGS_KEY));
        _settings.write(w);
    }
    for (i = 0; i < _languages.count; i++) {
        const Language *l = *CORE_ARRAY_AT(&_languages, Language *, i);
        if (l->layer.count() == 0) {
            continue;
        }
        if (!languages) {
            core_json_write_key(w, core_str_from_cstr(LANGUAGES_KEY));
            core_json_write_begin_object(w);
            languages = true;
        }
        core_json_write_key(w, core_str_make(l->id.cStr(), l->id.length()));
        l->layer.write(w);
    }
    if (languages) {
        core_json_write_end_object(w);
    }
    core_json_write_end_object(w);
}

void IDEEditorLayers::assign(const IDEEditorLayers &other)
{
    size_t i;
    if (&other == this) {
        return;
    }
    clear();
    _source = other._source;
    _settings.assign(other._settings);
    for (i = 0; i < other._languages.count; i++) {
        const Language *l = *CORE_ARRAY_AT(&other._languages, Language *, i);
        language(l->id.cStr()).assign(l->layer);
    }
}

bool IDEEditorLayers::empty() const
{
    size_t i;
    for (i = 0; i < _languages.count; i++) {
        if ((*CORE_ARRAY_AT(&_languages, Language *, i))->layer.count() > 0) {
            return false;
        }
    }
    return _settings.count() == 0;
}

void IDEEditorLayers::resolve(const IDEEditorLayers *ide, const IDEEditorLayers *project,
                              const char *language, int upTo, IDEResolvedConfig *out)
{
    const IDESettingsLayer *layers[IDE_EDITOR_ORIGIN_COUNT] = { NULL, NULL, NULL, NULL, NULL };
    int                     i;

    layers[IDE_EDITOR_IDE] = ide ? &ide->_settings : NULL;
    layers[IDE_EDITOR_IDE_LANGUAGE] = ide ? ide->findLanguage(language) : NULL;
    layers[IDE_EDITOR_PROJECT] = project ? &project->_settings : NULL;
    layers[IDE_EDITOR_PROJECT_LANGUAGE] = project ? project->findLanguage(language) : NULL;
    for (i = CORE_MAX(upTo, 0); i < IDE_EDITOR_ORIGIN_COUNT; i++) {
        layers[i] = NULL;
    }
    out->resolveEditor(layers, IDE_EDITOR_ORIGIN_COUNT, EDITOR_ORIGINS);
}

const char *const *IDEEditorLayers::originNames()
{
    return ORIGIN_NAMES;
}
