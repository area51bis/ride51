/*
 * ide/config/IDEEditorLayers.h - The editor's settings of one place (04 §2,
 * 05 §2): the IDE's (settings.json's "editor") or a project's code style
 * (ride51.json's "codeStyle"). A layer for every language ("settings") and
 * one for each language that has its own ("languages", by the id of its
 * IDELanguageService):
 *
 *   {"settings": {"editor.tabSize": 4},
 *    "languages": {"x86asm": {"editor.tabSize": 8, "editor.useTabs": true}}}
 *
 * resolve() gives a document's settings, the highest layer that gives a
 * valid value winning (IDEEditorOrigin):
 *   built-in default < the IDE's < the IDE's for the document's language
 *   < the open project's < the project's for the language.
 * Only the IDE's own layer gives the Editor category's settings (how the
 * editor shows and edits: IntelliJ keeps them out of code styles too); every
 * layer gives Code Style's. What a layer gives that cannot be used is left
 * out (IDEResolvedConfig's problems); the settings pages show it "not
 * valid".
 *
 * A language's layer is made when it is asked for; empty layers are not
 * written, and an empty object ({}) when none has anything. Unknown
 * members of a layer and layers of unknown languages are kept.
 *
 * IDEEditorSettingsSource is what a document asks for its settings
 * (IDEWorkspace: the IDE's and the open project's).
 *
 * Ownership: owns its layers. Thread-safety: none.
 */
#ifndef IDE_CONFIG_EDITOR_LAYERS_H
#define IDE_CONFIG_EDITOR_LAYERS_H

#include "ide/config/IDESettings.h"

/* Where an editor's resolved value came from, lowest first. */
enum IDEEditorOrigin {
    IDE_EDITOR_DEFAULT,
    IDE_EDITOR_IDE,
    IDE_EDITOR_IDE_LANGUAGE,
    IDE_EDITOR_PROJECT,
    IDE_EDITOR_PROJECT_LANGUAGE,
    IDE_EDITOR_ORIGIN_COUNT
};

class IDEEditorLayers {
public:
    IDEEditorLayers();
    ~IDEEditorLayers();

    IDESettingsLayer       &settings() { return _settings; }
    const IDESettingsLayer &settings() const { return _settings; }
    /* The layer of language `id`, made (empty) if it has none. */
    IDESettingsLayer       &language(const char *id);
    /* The layer of language `id`, or NULL. */
    const IDESettingsLayer *findLanguage(const char *id) const;

    void clear();
    /* Replaces the contents with `object`'s (NULL or not an object: empty);
     * `source` is its file, for the problems. */
    void read(const CoreJsonValue *object, const char *source);
    /* Writes the layers as a JSON object (see above). */
    void write(CoreJsonWriter *w) const;
    void assign(const IDEEditorLayers &other);
    bool empty() const;

    /* The settings of a document in `language` (NULL: every language's, the
     * languages' layers left out) from `ide`'s and `project`'s layers
     * (either may be NULL), those below origin `upTo` only (what the layer
     * of `upTo` inherits; IDE_EDITOR_ORIGIN_COUNT: all of them). */
    static void resolve(const IDEEditorLayers *ide, const IDEEditorLayers *project,
                        const char *language, int upTo, IDEResolvedConfig *out);
    /* The origins as the settings pages name them, by IDEEditorOrigin. */
    static const char *const *originNames();

private:
    struct Language;
    IDESettingsLayer _settings;
    CoreArray        _languages;   /* Language * */
    UIString         _source;

    Language *find(const char *id) const;

    IDEEditorLayers(const IDEEditorLayers &);
    IDEEditorLayers &operator=(const IDEEditorLayers &);
};

/* What gives a document in a language its editor's settings. */
class IDEEditorSettingsSource {
public:
    virtual ~IDEEditorSettingsSource();
    /* The settings of a document in `language` (an IDELanguageService's id). */
    virtual void editorSettings(const char *language, IDEResolvedConfig *out) const = 0;
};

#endif /* IDE_CONFIG_EDITOR_LAYERS_H */
