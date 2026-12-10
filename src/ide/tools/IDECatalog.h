/*
 * ide/tools/IDECatalog.h - The catalog (D-054, D-097): every tool,
 * toolchain profile and library the IDE knows, read from files. The IDE's
 * code names none of them: adding one is adding a file (05 §8).
 *
 * The catalog is RIDE51's, <program dir>/data/catalog/ (D-029), then the
 * user's, <program dir>/config/ride51/catalog/, each with the folders
 *   tools/<file>.json       a tool: what it is, where its programs are on
 *                           each host and the archive to install it from,
 *                           its environment, its diagnostics' rules, its
 *                           directives that read files, its own settings;
 *   toolchains/<file>.json  a toolchain: its profiles, one per platform
 *                           (IDEToolchain: steps, option rows, outputs,
 *                           debugging information's formats, requirements,
 *                           conversions, a new project's first source), its
 *                           own settings;
 *   libraries/<file>.json   a library: what is installed (as a tool) and,
 *                           per toolchain, its arguments (IDELibrary);
 *   templates/<file>        the first sources of new projects.
 * A file of the user's with the id of one of RIDE51's replaces it (a
 * toolchain: all its profiles). Every file is JSON with comments (13 §2),
 * "format": 1; its members are checked (an unknown one, a missing one, a
 * value of the wrong type, a regular expression that does not compile, a
 * tool, a setting, a conversion engine or a template that is not there):
 * a file with a problem is left out, the problem kept in problems() as
 * "<file>:<line>: <why>"; the catalog's problems never stop the IDE.
 * Lists are in the files' `order` (then their ids): the platform's first
 * profile is its default toolchain.
 *
 * The IDE reads its catalog when it starts and puts it in place
 * (setInstance: the process' one, documented global state, constant once
 * read); without one, instance() reads the program's the first time it is
 * asked (and keeps it while the process runs: the tests'); tests may read
 * others and put one in its place.
 *
 * Limits: files are read when the IDE starts (a change takes effect at
 * the next start); a setting is defined once (a second file's of the same
 * key is a problem).
 * Ownership: owns everything it read (its arena). Thread-safety: read
 * only, once loaded.
 */
#ifndef IDE_TOOLS_CATALOG_H
#define IDE_TOOLS_CATALOG_H

#include "core/arena.h"
#include "core/array.h"
#include "ide/build/IDELibraries.h"
#include "ide/build/IDEToolchains.h"
#include "ide/config/IDESettingsSchema.h"
#include "ide/tools/IDETools.h"
#include "ui/UIStringList.h"

class IDECatalog {
public:
    IDECatalog();
    ~IDECatalog();

    /* Reads the catalog in `dir` (RIDE51's), then the one in `userDir` (NULL: none); a
     * folder that is not there has nothing. What was read before is dropped. */
    void load(const char *dir, const char *userDir);
    /* The program's: <program dir>/data/catalog, then <program dir>/config/ride51/catalog. */
    void loadProgram();
    /* What could not be used, one line each: "<file>:<line>: <why>". */
    const UIStringList &problems() const { return _problems; }

    int                       toolCount() const { return (int)_tools.count; }
    const IDEToolInfo        &tool(int index) const;
    int                       toolchainCount() const { return (int)_toolchains.count; }
    const IDEToolchain       &toolchain(int index) const;
    int                       libraryCount() const { return (int)_libraries.count; }
    const IDELibrary         &library(int index) const;
    /* The settings the files define (05 §2), in their order. */
    int                       settingCount() const { return (int)_settings.count; }
    const IDESettingInfo     &setting(int index) const;

    /* The catalog the IDE uses: read from the program's directories the first time. */
    static const IDECatalog &instance();
    /* Puts `catalog` in its place (tests; NULL: read the program's again when asked); the
     * caller keeps it alive while it is used. */
    static void              setInstance(IDECatalog *catalog);

    struct Reader;   /* reads one file (internal) */

private:
    CoreArena    _arena;
    CoreArray    _tools;        /* IDEToolInfo* */
    CoreArray    _toolchains;   /* IDEToolchain* */
    CoreArray    _libraries;    /* IDELibrary* */
    CoreArray    _settings;     /* IDESettingInfo* */
    CoreArray    _owners;       /* const char*: the id of the file that defined each setting */
    UIStringList _problems;

    void clear();
    void loadFolder(const char *dir, const char *kind, bool user);
    void loadFile(const char *path, const char *templates, const char *kind, bool user);
    bool has(const CoreArray *list, const char *id) const;   /* an entry of id `id` */
    void drop(CoreArray *list, const char *id);
    /* Drops the settings of `owner` among the first `before` (a file of the user's replaces
     * RIDE51's: those it read itself are after). */
    void dropSettings(const char *owner, size_t before);
    void resolve();
    void sort();

    friend struct Reader;

    IDECatalog(const IDECatalog &);
    IDECatalog &operator=(const IDECatalog &);
};

#endif /* IDE_TOOLS_CATALOG_H */
