/*
 * ide/config/IDESettings.h - Settings in layers and their resolution (05
 * §3, D-053, D-055).
 *
 * IDESettingsLayer is one set of settings as a file gives them: a
 * platform's globals, a project's `settings`, a build configuration, a
 * target, a target's own for a build configuration, a run configuration.
 * It keeps every member it is given, in its order, known or not, valid or
 * not, so writing it back loses nothing (13 §4);
 * its values are copies it owns, with the line and column they had in
 * their file.
 *
 * IDEResolvedConfig is what a build, a run or a debug session receives
 * (02 §4: they hold no inheritance logic): for every setting of the
 * schema that applies to the platform, its value and where it came from,
 * the highest layer that gives a valid one winning:
 *   built-in default < platform globals < project < build configuration
 *   < target < the target's for the build configuration < run configuration
 *   (run.* keys only) (D-093).
 * It also resolves an editor's settings (resolveEditor: the Editor and
 * Code Style categories, from the layers IDEEditorLayers gives), and
 * a resource's properties (resolveResource, D-143), and then only those.
 * What a layer gives that cannot be used is left out and told in
 * problems(), "<file>:<line>:<column>: <why>" when the layer knows its
 * file: an unknown key, a key of another platform (but in the layers every
 * target shares, the project's, a build or a run configuration's, a key of
 * the platform of another of the project's targets), a value of the wrong
 * type or not among its choices, a key a run configuration may not give,
 * an editor's key in a build's layer and the other way round, an Editor
 * key in a layer that may give Code Style only.
 *
 * Ownership: each object owns its values. Thread-safety: none.
 */
#ifndef IDE_CONFIG_SETTINGS_H
#define IDE_CONFIG_SETTINGS_H

#include "core/array.h"
#include "ide/config/IDESettingsSchema.h"
#include "ui/UIString.h"

class IDESettingsLayer {
public:
    IDESettingsLayer();
    ~IDESettingsLayer();

    /* The file the layer comes from, for problems ("" if none). */
    void            setSource(const char *file) { _source.set(file); }
    const UIString &source() const { return _source; }

    void clear();
    /* Replaces the contents with the members of `object` (a JSON object). */
    void read(const CoreJsonValue &object);
    /* Writes the members as a JSON object. */
    void write(CoreJsonWriter *w) const;
    void assign(const IDESettingsLayer &other);
    bool equals(const IDESettingsLayer &other) const;

    int                  count() const { return (int)_members.count; }
    const char          *key(int index) const;
    const CoreJsonValue &value(int index) const;
    const CoreJsonValue *find(const char *key) const;
    /* Sets `key` to a copy of `value` (where it was, or last). */
    void set(const char *key, const CoreJsonValue &value);
    /* Sets `key` to a string, true or false, a whole number, or a list of strings. */
    void setString(const char *key, const char *text);
    void setFlag(const char *key, bool flag);
    void setNumber(const char *key, long number);
    void setList(const char *key, const UIStringList &items);
    /* Removes `key`; false if it was not there. */
    bool remove(const char *key);

private:
    struct Member;
    CoreArena _arena;     /* keys and values; rebuilt when it holds mostly garbage */
    CoreArray _members;   /* Member */
    UIString  _source;
    size_t    _dropped;   /* members replaced or removed since the arena was rebuilt */

    void compact();
    /* Sets `key` to the JSON text `json` (valid: the writer's). */
    void setJson(const char *key, const CoreStrBuf &json);

    IDESettingsLayer(const IDESettingsLayer &);
    IDESettingsLayer &operator=(const IDESettingsLayer &);
};

/* Where a resolved value came from, lowest first. */
enum IDESettingOrigin {
    IDE_ORIGIN_DEFAULT,
    IDE_ORIGIN_PLATFORM,
    IDE_ORIGIN_PROJECT,
    IDE_ORIGIN_CONFIG,
    IDE_ORIGIN_TARGET,
    IDE_ORIGIN_TARGET_CONFIG,   /* the target's for the build configuration */
    IDE_ORIGIN_RUN,
    IDE_ORIGIN_COUNT
};

class IDEResolvedConfig {
public:
    IDEResolvedConfig();
    ~IDEResolvedConfig();

    /* Resolves a build's settings for `platform` from `layers` (indexed by
     * origin; the default's entry and any other may be NULL); `shared`: the
     * platforms whose keys the layers every target shares may give
     * without a problem (NULL: none but `platform`). */
    void resolve(const char *platform, const IDESettingsLayer *const layers[IDE_ORIGIN_COUNT],
                 const UIStringList *shared = NULL);
    /* Resolves an editor's settings from `count` layers, lowest first,
     * their indexes their origins (the first, the default's, and any
     * other may be NULL); only the origins of `editorOrigins` (bits) may
     * give the Editor category's, the others Code Style's only. */
    void resolveEditor(const IDESettingsLayer *const *layers, int count, unsigned editorOrigins);
    /* Resolves a resource's properties for `platform` (D-143) from `count` layers, lowest
     * first, their indexes their origins (the first, the default's, and any other may be
     * NULL); those whose bits `everyTarget` has (1 << origin) are every target's (their keys
     * of the platforms of `shared` no problem). */
    void resolveResource(const char *platform, const IDESettingsLayer *const *layers,
                         int count, unsigned everyTarget, const UIStringList *shared = NULL);

    const char *platform() const { return _platform.cStr(); }
    /* The value of `key`, or NULL if no setting resolved has it. */
    const CoreJsonValue *value(const char *key) const;
    /* The origin of `key`'s value: an IDESettingOrigin, or an editor's layer's index. */
    int                  origin(const char *key) const;
    /* Typed reads of a key the schema has with that type (asserted). */
    const char *string(const char *key) const;
    bool        flag(const char *key) const;
    int         number(const char *key) const;
    void        list(const char *key, UIStringList *out) const;

    const UIStringList &problems() const { return _problems; }
    static const char  *originName(IDESettingOrigin origin);

private:
    struct Entry;
    CoreArena    _arena;
    Entry       *_entries;   /* one per setting of the schema */
    UIString     _platform;
    UIStringList _shared;          /* resolve's */
    UIStringList _problems;
    IDESettingUse _use;            /* what is resolved: a build's, the editor's, a resource's */
    unsigned     _editorOrigins;   /* resolveEditor's */
    unsigned     _everyTarget;     /* resolveResource's: its origins' bits */

    const Entry *entry(const char *key) const;
    /* Starts again from the built-in defaults of the settings resolved. */
    void         start(const char *platform, IDESettingUse use, unsigned editorOrigins);
    void         take(const IDESettingsLayer &layer, int origin);
    /* Whether `layer` (of `origin`) may not give `info`'s setting `key` (NULL if
     * unknown); why into `why` (nothing when it is no problem: another target's). */
    bool         refused(const IDESettingInfo *info, const char *key, int origin,
                         CoreStrBuf *why) const;
    bool         sharedLayer(int origin) const;
    bool         sharedKey(const IDESettingInfo &info, int origin) const;
    bool         sharedValue(const IDESettingInfo &info, int origin,
                             const CoreJsonValue &value) const;
    void         problem(const IDESettingsLayer &layer, const CoreJsonValue &at, const char *why);

    IDEResolvedConfig(const IDEResolvedConfig &);
    IDEResolvedConfig &operator=(const IDEResolvedConfig &);
};

#endif /* IDE_CONFIG_SETTINGS_H */
