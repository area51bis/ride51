/*
 * ide/workspace/IDEProject.h - A project: its file, `ride51.json` (05 §4,
 * D-053, D-093, format 1), read, checked and written.
 *
 * The project's own members are checked when it is read: `name` (default:
 * the directory's name), `sources` (default ["./src"], directories) and
 * `resources` (default the contents of ./res: as cp takes them,
 * IDEResources), lists; `main` (the file whole-program tools start from,
 * none by default); `dist` (default "./dist", inside the project's
 * directory); `settings` (an object); three named lists (IDEProjectList):
 *   - `configs`, the build configurations (an object, each an object of
 *     settings; `debug` and `release` when the file has none): how it is
 *     built;
 *   - `targets`, what it is built for (required, an object; each has its
 *     `platform`, one of the IDE's, its `settings`, and `configs`: its own
 *     for a build configuration, by its name), Visual Studio's platforms
 *     (D-093);
 *   - `run`, the run configurations (a list, each with a `name` and its
 *     `settings`; one, "Default", when the file has none);
 * and `codeStyle` (an object: the project's code style over the IDE's,
 * IDEEditorLayers). A member that is wrong stops the reading with
 * "<file>:<line>:<column>: why". Settings are not checked here: resolve()
 * hands them to IDEResolvedConfig, which tells what it cannot use.
 *
 * Writing keeps every member it does not know, at the top, in each target
 * and in each run configuration, and writes the defaults only when the
 * file had them or they were changed (the file keeps what it overrides,
 * D-053).
 *
 * Paths in the file are relative to the project's directory (or
 * absolute, for sources and resources); absolute() resolves them. A build
 * of a target in a configuration puts its own files in
 * `<dir>/build/<target>/<config>` (buildDir()) and the program in
 * `<dist>/<target>` (distDir()).
 *
 * Entries of the three lists are added (a copy of another's settings, or
 * none), renamed and removed (never the last one); their names are those
 * validName() takes, since a target's and a build configuration's are
 * directories under build/ and all of them name commands of the Project
 * menu. A build configuration renamed or removed takes the targets' own
 * settings for it along.
 *
 * Limits: one program per project (D-053: `programs` later); no per-file
 * settings; a renamed or removed target or build configuration leaves its
 * directories behind.
 * Ownership: owns everything it holds. Thread-safety: none.
 */
#ifndef IDE_WORKSPACE_PROJECT_H
#define IDE_WORKSPACE_PROJECT_H

#include "ide/config/IDEEditorLayers.h"
#include "ide/config/IDESettings.h"

/* The project's named lists. */
enum IDEProjectList {
    IDE_LIST_CONFIG,   /* build configurations */
    IDE_LIST_TARGET,
    IDE_LIST_RUN,      /* run configurations */
    IDE_LIST_COUNT
};

class IDEProject {
public:
    static const char FILE_NAME[];   /* "ride51.json" */
    static const int  FORMAT = 2;   /* 2: the catalog's libraries in build.libraries */

    IDEProject();
    ~IDEProject();

    /* A new project in `dir` (absolute), with the defaults and one target of
     * `platform`, named after it ("" for none); nothing is written until save(). */
    void create(const char *dir, const char *platform);
    /* Reads the project of file `file` (absolute). False, the project
     * left empty, if it cannot be read or a member of its own is wrong. */
    bool load(const char *file, CoreError *err);
    /* Writes the file, atomically. */
    bool save(CoreError *err) const;
    /* Makes this project a copy of `other` (the settings dialog edits one). */
    void assign(const IDEProject &other);

    const UIString &file() const { return _file; }
    const UIString &dir() const { return _dir; }
    const char     *name() const;
    void            setName(const char *name) { _name.set(name); }
    UIStringList   &sources() { return _sources; }
    UIStringList   &resources() { return _resources; }
    const UIStringList &sources() const { return _sources; }
    const UIStringList &resources() const { return _resources; }
    const UIString &main() const { return _main; }
    void            setMain(const char *path) { _main.set(path); }
    const UIString &dist() const { return _dist; }
    /* False, unchanged, if `path` leaves the project's directory. */
    bool            setDist(const char *path);

    IDESettingsLayer       &settings() { return _settings; }
    const IDESettingsLayer &settings() const { return _settings; }
    /* The project's code style (the editor's Code Style settings over the IDE's). */
    IDEEditorLayers        &codeStyle() { return _codeStyle; }
    const IDEEditorLayers  &codeStyle() const { return _codeStyle; }

    /* What an entry of `list` is called ("build configuration", "target", "run
     * configuration"). */
    static const char      *what(IDEProjectList list);
    /* The entries of `list`. */
    int                     count(IDEProjectList list) const;
    const char             *name(IDEProjectList list, int index) const;
    IDESettingsLayer       &layer(IDEProjectList list, int index);
    const IDESettingsLayer &layer(IDEProjectList list, int index) const;
    /* The entry of `list` named `name`, or -1. */
    int                     find(IDEProjectList list, const char *name) const;
    /* Adds `name` to `list`, its settings a copy of entry `from`'s (-1: none; a target
     * copies its own for each build configuration too); a target is of `platform` (NULL:
     * `from`'s). Its index, or -1 if the name is not valid or taken, or a target would
     * have no platform. */
    int                     add(IDEProjectList list, const char *name, int from,
                                const char *platform = NULL);
    /* False if the name is not valid or taken by another. */
    bool                    rename(IDEProjectList list, int index, const char *name);
    /* False if it is the last one. */
    bool                    remove(IDEProjectList list, int index);

    /* Target `target`'s platform. */
    const char             *targetPlatform(int target) const;
    /* The platforms of the targets, each once, appended to `out`. */
    void                    targetPlatforms(UIStringList *out) const;
    /* Target `target`'s own settings for build configuration `config`; made empty
     * when it has none. */
    IDESettingsLayer       &targetConfig(int target, int config);
    /* The same, or NULL when it has none. */
    const IDESettingsLayer *findTargetConfig(int target, int config) const;

    /* Whether `name` can name an entry of a list: 1 to 32 ASCII
     * letters, digits, blanks, '-', '_' and '.', starting with a letter or
     * a digit and not ending with a blank; why not in `why`. */
    static bool             validName(const char *name, CoreError *why);

    /* `path` (from the file) as an absolute path, normalized. */
    void absolute(const char *path, UIString *out) const;
    /* The files of its sources' and resources' trees matching `mask` ("*.c;*.h"; empty:
     * all), hidden ones and the build and dist directories left out, at most `max`,
     * appended to `out` (absolute). */
    void files(const char *mask, int max, UIStringList *out) const;
    /* Where a build of target `target` in build configuration `config` puts its files. */
    void buildDir(int config, int target, UIString *out) const;
    /* Where it puts the program, and the resources on MS-DOS (absolute). */
    void distDir(int target, UIString *out) const;
    /* The settings of target `target` in build configuration `config` (-1: none, the
     * target's alone) and run configuration `run` (-1: none) over its platform's
     * `platformGlobals` (NULL: none). */
    void resolve(int config, int target, int run, const IDESettingsLayer *platformGlobals,
                 IDEResolvedConfig *out) const;

private:
    struct Named;
    struct Member;
    struct ListInfo;
    static const Member   MEMBERS[];
    static const ListInfo LISTS[IDE_LIST_COUNT];
    UIString         _file;
    UIString         _dir;
    UIString         _dirName;    /* the default name */
    UIString         _name;       /* "" : the directory's */
    UIStringList     _sources;
    UIStringList     _resources;
    UIString         _main;
    UIString         _dist;
    IDESettingsLayer _settings;
    IDEEditorLayers  _codeStyle;
    CoreArray        _lists[IDE_LIST_COUNT];   /* Named*, by IDEProjectList */
    unsigned         _given;     /* bit per MEMBERS entry: the file had it */
    IDESettingsLayer _extra;     /* members it does not know, kept */

    void reset(const char *dir);
    static void clearNamed(CoreArray *list);
    Named *addNamed(CoreArray *list, const char *name);
    Named *named(IDEProjectList list, int index) const;
    static int findNamed(const CoreArray &list, const char *name);
    static void copyNamed(CoreArray *to, const CoreArray &from);
    static void copyInto(Named *to, const Named &from, const char *source);
    bool fail(CoreError *err, const CoreJsonValue &at, const char *why) const;
    bool readRoot(const CoreJsonValue &root, CoreError *err);
    /* Readers and writers of the members (MEMBERS). */
    bool readName(const CoreJsonValue &v, CoreError *err);
    bool readSources(const CoreJsonValue &v, CoreError *err);
    bool readResources(const CoreJsonValue &v, CoreError *err);
    bool readMain(const CoreJsonValue &v, CoreError *err);
    bool readDist(const CoreJsonValue &v, CoreError *err);
    bool readSettings(const CoreJsonValue &v, CoreError *err);
    bool readConfigs(const CoreJsonValue &v, CoreError *err);
    bool readTargets(const CoreJsonValue &v, CoreError *err);
    bool readTarget(const CoreJsonMember &m, CoreError *err);
    bool readRuns(const CoreJsonValue &v, CoreError *err);
    bool readCodeStyle(const CoreJsonValue &v, CoreError *err);
    void writeName(CoreJsonWriter *w) const;
    void writeSources(CoreJsonWriter *w) const;
    void writeResources(CoreJsonWriter *w) const;
    void writeMain(CoreJsonWriter *w) const;
    void writeDist(CoreJsonWriter *w) const;
    void writeSettings(CoreJsonWriter *w) const;
    void writeConfigs(CoreJsonWriter *w) const;
    void writeTargets(CoreJsonWriter *w) const;
    void writeRuns(CoreJsonWriter *w) const;
    void writeCodeStyle(CoreJsonWriter *w) const;
    static void writeMembers(CoreJsonWriter *w, void *user);

    IDEProject(const IDEProject &);
    IDEProject &operator=(const IDEProject &);
};

/* The files of `dir`'s tree matching `mask` (as IDEProject::files), but those under `skip`,
 * hidden ones left out, at most `max`, appended to `out`. */
void ideListTree(const char *dir, const char *mask, const UIStringList &skip, int max,
                 UIStringList *out);

#endif /* IDE_WORKSPACE_PROJECT_H */
