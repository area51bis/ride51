/*
 * ide/workspace/IDEWorkspace.h - The project open in the IDE and its
 * active configurations (D-053, D-055): what Build, Run and Debug act on.
 *
 * One project at a time. While one is open, Build, Run and Debug act on
 * it in its active build configuration, target and run configuration (the
 * user, 2026-11-23: always the project; D-093), the platform the active
 * target's; without one nothing builds or runs (D-104), and the context
 * is the current document's (setLooseFile), only for its analysis: the
 * global platform (MS-DOS until the selector exists, 05 §1), or the first
 * platform whose toolchains take it when the global one's do not (a .z51
 * is the Spectrum's), over that platform's globals. resolve() gives
 * either context's settings;
 * platformOf() and resolveFor() give those of any file (the language
 * services ask for the documents they analyse). usesMain() says
 * whether the context's toolchain makes the program from the file the
 * project's `main` names (NASM alone, SjASMPlus: an assembler's program
 * starts at its first byte); Z51 finds its own (the source with `fn
 * main()`), and the others build every source (Open Watcom, DJGPP, z88dk).
 *
 * The documents' editor settings (IDEEditorSettingsSource) are the IDE's
 * (setEditorSettings) under the open project's code style, whatever the
 * document is (as the context of a build).
 *
 * Which entries are active is the user's state, not the project's:
 * `<project>/.ride51/workspace.json` (D-072, D-075), {"format": 1, "config": "debug",
 * "target": "zx48", "run": "Default"} and the parts of the state clients (the debugger's
 * "breakpoints" and "watches", the recent files), written when it changes; a name the
 * project no longer has falls back to its list's first. Without a project the
 * clients' parts are kept in the IDE's own state file (setLooseStateFile:
 * config/ride51/workspace.json, D-081), the state of the files outside a project.
 *
 * create() makes a new project: `<location>/<name>/` with ride51.json,
 * src/ and res/, and, if asked, a first source that builds with the
 * toolchain chosen, as its profile says (IDEToolchainStarter, the
 * catalog's: a C program for Open Watcom; a .COM for NASM alone, which is
 * then the project's main and its format), then opens it.
 *
 * The open project is trusted or not (D-114): only a trusted one builds and
 * runs its Z51 files' external commands. Whoever opens it says which
 * (IDEProjectManager: its list of trusted projects, or the user's answer);
 * a project made with create() is trusted; trust() trusts the open one.
 *
 * Listeners hear what changed (IDEWorkspaceChange bits).
 *
 * Limits: one project; the last project is not reopened when the IDE
 * starts; the global platform selector is MS-DOS.
 * Ownership: owns its project; not the platform globals nor the
 * listeners. Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_WORKSPACE_H
#define IDE_WORKSPACE_WORKSPACE_H

#include "ide/build/IDEToolchains.h"
#include "ide/config/IDEPlatformGlobals.h"
#include "ide/workspace/IDEProject.h"

class IDEWorkspace;

/* What changed in the workspace (bits). */
enum IDEWorkspaceChange {
    IDE_WORKSPACE_PROJECT = 1 << 0,    /* a project was opened or closed */
    IDE_WORKSPACE_ACTIVE = 1 << 1,     /* the active configuration, target or run configuration */
    IDE_WORKSPACE_CONTENTS = 1 << 2,   /* the project's file: members, settings, configurations */
    IDE_WORKSPACE_FILES = 1 << 3,      /* files of the project were added, renamed or removed */
    IDE_WORKSPACE_TRUST = 1 << 4       /* the open project became trusted */
};

class IDEWorkspaceListener {
public:
    virtual ~IDEWorkspaceListener();
    /* `what`: IDEWorkspaceChange bits. */
    virtual void workspaceChanged(IDEWorkspace &workspace, unsigned what) = 0;
};

/* A part of the user's state kept with the project in .ride51/workspace.json, or without one in
 * the loose state file (the debugger's breakpoints and watches, the recent files): read when a
 * project opens or closes and when the loose state file is set (NULL: there is none), written
 * whenever saveState() is called. */
class IDEWorkspaceState {
public:
    virtual ~IDEWorkspaceState();
    /* `root`: the state file's object, or NULL; `dir`: the project's directory ("" for none:
     * the loose state). */
    virtual void readWorkspaceState(const CoreJsonValue *root, const char *dir) = 0;
    /* Its members of the state file's object. */
    virtual void writeWorkspaceState(CoreJsonWriter *w, const char *dir) const = 0;
};

/* What New project makes. */
struct IDENewProjectSpec {
    UIString location;    /* the directory the project's goes in */
    UIString name;        /* the project's directory and name */
    UIString platform;
    UIString toolchain;
    bool     starter;     /* a first source */

    IDENewProjectSpec() : starter(true) {}
};

class IDEWorkspace : public IDEEditorSettingsSource {
public:
    static const char STATE_FILE[];   /* ".ride51/workspace.json" */

    /* `globals`: each platform's global settings (not owned; may be NULL). */
    explicit IDEWorkspace(IDEPlatformGlobals *globals);
    virtual ~IDEWorkspace();

    /* The IDE's editor settings (not owned; NULL: the built-in defaults). */
    void                   setEditorSettings(const IDEEditorLayers *ide) { _editor = ide; }
    const IDEEditorLayers *editorSettings() const { return _editor; }
    /* IDEEditorSettingsSource: the IDE's, then the open project's code style. */
    virtual void editorSettings(const char *language, IDEResolvedConfig *out) const;

    void addListener(IDEWorkspaceListener *listener);
    void removeListener(IDEWorkspaceListener *listener);
    /* Parts of the user's state (not owned), in the order added; removed before they go. */
    void addStateClient(IDEWorkspaceState *client);
    void removeStateClient(IDEWorkspaceState *client);
    /* The state file without a project (absolute; "": none, nothing kept), read now for the
     * clients when no project is open. */
    void setLooseStateFile(const char *path);
    /* Writes the state file with the clients' parts: the open project's, else the loose one. */
    void saveState() const;
    /* Tells the listeners (IDEWorkspaceChange bits). */
    void changed(unsigned what);

    /* The open project, or NULL. */
    IDEProject *project() { return _open ? &_project : NULL; }
    const IDEProject *project() const { return _open ? &_project : NULL; }

    /* Opens the project of file `file` (absolute), closing the one open; `trusted`: whether
     * it is (see above). False, nothing changed, if it cannot be read. */
    bool open(const char *file, CoreError *err, bool trusted = true);
    void close();
    /* Whether the open project is trusted (false without one). */
    bool trusted() const { return _open && _trusted; }
    /* The open project becomes trusted; tells IDE_WORKSPACE_TRUST. */
    void trust();
    /* Makes the project of `spec` and opens it, trusted; the first source's path
     * in `starter` ("" without one). False, with why, if the directory
     * exists and is not empty, or something cannot be written. */
    bool create(const IDENewProjectSpec &spec, UIString *starter, CoreError *err);
    /* The project becomes `edited` (the settings dialog's copy) and is
     * written; the entries named `active` become the active ones of their lists
     * (missing: the first). */
    bool update(const IDEProject &edited, const UIString active[IDE_LIST_COUNT],
                CoreError *err);
    /* Writes the open project's file and tells IDE_WORKSPACE_CONTENTS. */
    bool save(CoreError *err);
    /* Sets `key` to `value` where the settings dialogs keep it, and writes it: a Run setting
     * in the active run configuration, another in the highest active layer that gives it
     * (the active target's own for the active configuration, the target, the
     * configuration), else in the project's own settings; without a project, in the
     * platform's settings (Tools ▸ Platform settings). Tells IDE_WORKSPACE_CONTENTS. */
    bool setSetting(const char *key, const char *value, CoreError *err);

    /* The active entry of `list` (-1 without a project). */
    int  active(IDEProjectList list) const { return _open ? _active[list] : -1; }
    void setActive(IDEProjectList list, int index);

    /* The current loose file (absolute; "" for none or a new document): without a project, the
     * context's platform is its own. Tells IDE_WORKSPACE_ACTIVE when that platform changes. */
    void                    setLooseFile(const char *path);
    /* The active target's platform, or the current loose file's (see above). */
    const char             *platform() const;
    /* The active target's platform, or loose file `file`'s. */
    const char             *platformOf(const char *file) const;
    /* Each platform's globals (not owned; NULL: none). */
    IDEPlatformGlobals     *platformGlobals() const { return _globals; }
    /* `platform`'s globals, or NULL without them. */
    const IDESettingsLayer *globals(const char *platform) const;
    /* The settings of the context (see above). */
    void resolve(IDEResolvedConfig *out) const;
    /* The settings a file is analysed with: the project's, or those of loose file `file`. */
    void resolveFor(const char *file, IDEResolvedConfig *out) const;
    /* Whether the context's toolchain builds the program from the project's `main` (see above). */
    bool usesMain() const;

    /* Whether `platform` has a toolchain (a new project needs one). */
    static bool        hasToolchains(const char *platform);
    /* The first source a new project of `toolchain` starts with
     * ("src/main.c"), or NULL if it has none. */
    static const char *starterFile(const char *platform, const char *toolchain);

private:
    IDEPlatformGlobals *_globals;
    const IDEEditorLayers *_editor;
    IDEProject          _project;
    bool                _open;
    bool                _trusted;
    int                 _active[IDE_LIST_COUNT];   /* by IDEProjectList */
    CoreArray           _listeners;   /* IDEWorkspaceListener* */
    CoreArray           _stateClients;   /* IDEWorkspaceState* */
    UIString            _looseState;     /* the state file without a project */
    const char         *_globalPlatform;   /* the global selector's */
    UIString            _looseFile;

    void statePath(UIString *out) const;   /* the state file: the project's, else the loose */
    void readState();
    void writeState() const;
    static void writeStateMembers(CoreJsonWriter *w, void *user);
    bool writeStarter(const IDEToolchain &toolchain, UIString *path, CoreError *err);

    IDEWorkspace(const IDEWorkspace &);
    IDEWorkspace &operator=(const IDEWorkspace &);
};

#endif /* IDE_WORKSPACE_WORKSPACE_H */
