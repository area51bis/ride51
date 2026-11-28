/*
 * ide/workspace/IDEProject.h - A project: its file, `ride51.json` (05 §4,
 * D-053, format 1), read, checked and written.
 *
 * The project's own members are checked when it is read: `platform`
 * (required, one of the IDE's), `name` (default: the directory's name),
 * `sources` (default ["./src"], directories) and `resources` (default the
 * contents of ./res: as cp takes them, IDEResources), lists; `main` (the
 * file whole-program tools start from, none by default); `dist` (default
 * "./dist", inside the project's directory); `settings` (an object); `configs` (an object of build
 * configurations, each an object; `debug` and `release` when the file has
 * none); `run` (a list of run configurations, each with a `name` and its
 * `settings`; one, "Default", when the file has none); `codeStyle` (an
 * object: the project's code style over the IDE's, IDEEditorLayers). A member that is
 * wrong stops the reading with "<file>:<line>:<column>: why". Settings
 * are not checked here: resolve() hands them to IDEResolvedConfig, which
 * tells what it cannot use.
 *
 * Writing keeps every member it does not know, at the top and in each run
 * configuration, and writes the defaults only when the file had them or
 * they were changed (the file keeps what it overrides, D-053).
 *
 * Paths in the file are relative to the project's directory (or
 * absolute, for sources and resources); absolute() resolves them. The
 * build's own files go to `<dir>/build/<config>` (buildDir()).
 *
 * Build and run configurations are added (a copy of another's settings, or
 * none), renamed and removed (never the last one); their names are those
 * validName() takes, since a build configuration's is a directory under
 * build/ and both name commands of the Project menu.
 *
 * Limits: one program per project (D-053: `targets` later; a file that has
 * them is read, the member kept and not used); no per-file settings; a
 * renamed or removed build configuration leaves its build/<name> behind.
 * Ownership: owns everything it holds. Thread-safety: none.
 */
#ifndef IDE_WORKSPACE_PROJECT_H
#define IDE_WORKSPACE_PROJECT_H

#include "ide/config/IDEEditorLayers.h"
#include "ide/config/IDESettings.h"

class IDEProject {
public:
    static const char FILE_NAME[];   /* "ride51.json" */
    static const int  FORMAT = 1;

    IDEProject();
    ~IDEProject();

    /* A new project of `platform` in `dir` (absolute), with the defaults;
     * nothing is written until save(). */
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
    const UIString &platform() const { return _platform; }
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

    int                     configCount() const { return (int)_configs.count; }
    const char             *configName(int index) const;
    IDESettingsLayer       &config(int index);
    const IDESettingsLayer &config(int index) const;
    /* The configuration named `name`, or -1. */
    int                     findConfig(const char *name) const;
    /* Adds build configuration `name`, its settings a copy of
     * configuration `from`'s (-1: none); its index, or -1 if the name is
     * not valid or taken. */
    int                     addConfig(const char *name, int from);
    /* False if the name is not valid or taken by another. */
    bool                    renameConfig(int index, const char *name);
    /* False if it is the last one. */
    bool                    removeConfig(int index);

    int                     runCount() const { return (int)_runs.count; }
    const char             *runName(int index) const;
    IDESettingsLayer       &run(int index);
    const IDESettingsLayer &run(int index) const;
    int                     findRun(const char *name) const;
    int                     addRun(const char *name, int from);
    bool                    renameRun(int index, const char *name);
    bool                    removeRun(int index);

    /* Whether `name` can name a build or run configuration: 1 to 32 ASCII
     * letters, digits, blanks, '-', '_' and '.', starting with a letter or
     * a digit and not ending with a blank; why not in `why`. */
    static bool             validName(const char *name, CoreError *why);

    /* `path` (from the file) as an absolute path, normalized. */
    void absolute(const char *path, UIString *out) const;
    /* The files of its sources' and resources' trees matching `mask` ("*.c;*.h"; empty:
     * all), hidden ones and the build and dist directories left out, at most `max`,
     * appended to `out` (absolute). */
    void files(const char *mask, int max, UIStringList *out) const;
    /* Where build configuration `config` puts the build's files. */
    void buildDir(int config, UIString *out) const;
    /* The settings of build configuration `config` and run configuration
     * `run` (-1: none) over `platformGlobals` (NULL: none). */
    void resolve(int config, int run, const IDESettingsLayer *platformGlobals,
                 IDEResolvedConfig *out) const;

private:
    struct Named;
    struct Member;
    static const Member MEMBERS[];
    UIString         _file;
    UIString         _dir;
    UIString         _dirName;    /* the default name */
    UIString         _name;       /* "" : the directory's */
    UIString         _platform;
    UIStringList     _sources;
    UIStringList     _resources;
    UIString         _main;
    UIString         _dist;
    IDESettingsLayer _settings;
    IDEEditorLayers  _codeStyle;
    CoreArray        _configs;   /* Named* */
    CoreArray        _runs;      /* Named* */
    unsigned         _given;     /* bit per MEMBERS entry: the file had it */
    IDESettingsLayer _extra;     /* members it does not know, kept */

    void reset(const char *dir);
    void clearNamed(CoreArray *list);
    Named *addNamed(CoreArray *list, const char *name);
    static int findNamed(const CoreArray &list, const char *name);
    static void copyNamed(CoreArray *to, const CoreArray &from);
    int  addNamedCopy(CoreArray *list, const char *name, int from);
    bool renameNamed(CoreArray *list, int index, const char *name);
    bool removeNamed(CoreArray *list, int index);
    bool fail(CoreError *err, const CoreJsonValue &at, const char *why) const;
    bool readRoot(const CoreJsonValue &root, CoreError *err);
    /* Readers and writers of the members (MEMBERS). */
    bool readName(const CoreJsonValue &v, CoreError *err);
    bool readPlatform(const CoreJsonValue &v, CoreError *err);
    bool readSources(const CoreJsonValue &v, CoreError *err);
    bool readResources(const CoreJsonValue &v, CoreError *err);
    bool readMain(const CoreJsonValue &v, CoreError *err);
    bool readDist(const CoreJsonValue &v, CoreError *err);
    bool readSettings(const CoreJsonValue &v, CoreError *err);
    bool readConfigs(const CoreJsonValue &v, CoreError *err);
    bool readRuns(const CoreJsonValue &v, CoreError *err);
    bool readCodeStyle(const CoreJsonValue &v, CoreError *err);
    void writeName(CoreJsonWriter *w) const;
    void writePlatform(CoreJsonWriter *w) const;
    void writeSources(CoreJsonWriter *w) const;
    void writeResources(CoreJsonWriter *w) const;
    void writeMain(CoreJsonWriter *w) const;
    void writeDist(CoreJsonWriter *w) const;
    void writeSettings(CoreJsonWriter *w) const;
    void writeConfigs(CoreJsonWriter *w) const;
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
