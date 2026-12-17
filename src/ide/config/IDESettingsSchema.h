/*
 * ide/config/IDESettingsSchema.h - The settings schema (05 §2, D-053,
 * D-055): every setting a project, a platform's globals, a build
 * configuration or a run configuration may give, with its one definition.
 *
 * The IDE's own settings are its table; a tool's or a toolchain's own
 * (`tool.<id>.*`, Open Watcom's `dos.extender`) are defined by its file of
 * the catalog (IDECatalog, D-097), after the IDE's; an emulator's
 * (`zx.roms`, `dos.ram`) are its description's (IDEEmulators, D-135),
 * last.
 *
 * A setting has a key ("build.optimize"), a type, a default (JSON text),
 * a label and a description for the Project settings dialog, the
 * category that is its page there, the platform it belongs to (NULL: all)
 * and, for a choice, its values: fixed, or from the toolchain profiles
 * (`toolchain`, `assembler`: the default is then the platform's first). Keys are
 * namespaced: common ones that every toolchain translates (`build.*`),
 * the platform's (`cpu`, `dos.*`), the extra flags of one tool
 * (`tool.<id>.*`) and the run's (`run.*`, dos.cpu and the emulators', the
 * Run category: the only ones a run configuration takes). The editor's
 * (`editor.*`) are of the Editor category (how the editor shows and
 * edits: the IDE's only) or of Code Style (the files' own style: the
 * IDE's, a language's, a project's); a build never takes them, the
 * editor never takes the others (useOf()). A resource's
 * (`resource.*`, `image.*`, D-143) are its Properties' only, never a
 * build's or an editor's layers'.
 *
 * check() tells whether a JSON value is valid for a setting (its type, a
 * choice among its values for the platform, a whole number within its
 * range) and why not.
 *
 * Limits: the catalog's settings are read when the IDE starts, the
 * emulators' the first time the schema is asked for them.
 * Thread-safety: the table and the catalog are constant.
 */
#ifndef IDE_CONFIG_SETTINGS_SCHEMA_H
#define IDE_CONFIG_SETTINGS_SCHEMA_H

#include "core/json.h"
#include "ui/UIStringList.h"

enum IDESettingType {
    IDE_SETTING_STRING,
    IDE_SETTING_PATH_LIST,     /* a JSON array of paths, relative to the project's directory */
    IDE_SETTING_CHOICE,        /* one of the setting's values */
    IDE_SETTING_BOOL,
    IDE_SETTING_STRING_LIST,   /* a JSON array of strings */
    IDE_SETTING_INT,           /* a whole number within [minimum, maximum] */
    IDE_SETTING_TYPE_COUNT
};

/* Where a choice's values come from. */
enum IDESettingChoices {
    IDE_CHOICES_NONE,          /* not a choice */
    IDE_CHOICES_FIXED,         /* the setting's own list */
    IDE_CHOICES_TOOLCHAINS,    /* the platform's toolchain profiles */
    IDE_CHOICES_ASSEMBLERS     /* the assemblers the platform's profiles offer */
};

/* A value of a fixed choice and how the dialog shows it. */
struct IDESettingValue {
    const char *value;      /* "speed" */
    const char *label;      /* "Speed" */
    const char *platforms;   /* only those platforms' ("sms gg"); NULL: every one's */
};

/* The pages settings are edited on: those of the Project and Platform
 * settings dialogs, in their order (what a build and a run are made
 * with), then the editor's. */
enum IDESettingCategory {
    IDE_CATEGORY_TOOLS,       /* toolchain, assembler */
    IDE_CATEGORY_BUILD,       /* build.* */
    IDE_CATEGORY_PLATFORM,    /* the platform's own: cpu, dos.* */
    IDE_CATEGORY_FLAGS,       /* tool.<id>.*: what each tool is given besides */
    IDE_CATEGORY_RUN,         /* run.* */
    IDE_CATEGORY_EDITOR,      /* editor.*: how the editor shows and edits (Settings ▸ Editor) */
    IDE_CATEGORY_CODE_STYLE,  /* editor.*: the files' own style (Code Style) */
    IDE_CATEGORY_RESOURCE,    /* resource.*, image.*: a resource's properties (D-143) */
    IDE_CATEGORY_COUNT
};

/* The categories of a build's and a run's settings: those before the editor's. */
enum { IDE_BUILD_CATEGORY_COUNT = IDE_CATEGORY_EDITOR };

/* What a category's settings are for: a build's (and a run's) layers, the editor's or a
 * resource's Properties; a layer of one never gives the others'. */
enum IDESettingUse {
    IDE_USE_BUILD,
    IDE_USE_EDITOR,
    IDE_USE_RESOURCE,
    IDE_USE_COUNT
};

struct IDESettingInfo {
    const char            *key;
    IDESettingType         type;
    const char            *defaultJson;   /* the built-in default, as JSON text;
                                           * NULL: the first of its choices */
    IDESettingCategory     category;
    const char            *platform;      /* "msdos"; NULL: every platform */
    const char            *label;
    const char            *description;
    IDESettingChoices      choices;
    const IDESettingValue *values;        /* IDE_CHOICES_FIXED: ends with a NULL value */
    int                    minimum;       /* IDE_SETTING_INT: its range */
    int                    maximum;
};

class IDESettingsSchema {
public:
    static int                   count();
    static const IDESettingInfo &at(int index);
    /* The setting `key`, or NULL if the schema has none. */
    static const IDESettingInfo *find(const char *key);
    /* Its index (at()), or -1. */
    static int                   indexOf(const char *key);
    /* The IDE's own setting `key` (not the catalog's), or NULL. */
    static const IDESettingInfo *findBuiltIn(const char *key);
    static const char           *categoryName(IDESettingCategory category);
    static const char           *typeName(IDESettingType type);
    /* Whether `info` applies to projects of `platform`. */
    static bool                  appliesTo(const IDESettingInfo &info, const char *platform);
    /* Whether `key` may be given by a run configuration: the Run category's (run.*, dos.cpu
     * and the emulators' own settings). */
    static bool                  isRunKey(const char *key);
    /* What `category`'s settings are for. */
    static IDESettingUse         useOf(IDESettingCategory category);
    /* Whether `type` is a list: a layer's list adds to the layers' below
     * (as Visual Studio's %(PreprocessorDefinitions)), it does not replace it. */
    static bool                  isList(IDESettingType type);
    /* The values `info` may take on `platform` (a choice), appended. */
    /* The words a fixed choice's value `value` shows as on `platform` (the value itself when
     * it has none). */
    static const char *choiceLabel(const IDESettingInfo &info, const char *platform,
                                   const char *value);
    static void choiceValues(const IDESettingInfo &info, const char *platform,
                             UIStringList *out);
    /* Whether `value` is valid for `info` on `platform`; why not in `why`. */
    static bool check(const IDESettingInfo &info, const char *platform,
                      const CoreJsonValue &value, CoreError *why);
    /* The built-in default of `info` on `platform`, made in `arena` (the
     * tests check every one is valid); NULL when it has none there (a
     * choice of the platform's toolchains when it has none). */
    static const CoreJsonValue *defaultValue(const IDESettingInfo &info, const char *platform,
                                             CoreArena *arena);
};

#endif /* IDE_CONFIG_SETTINGS_SCHEMA_H */
