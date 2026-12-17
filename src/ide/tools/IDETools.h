/*
 * ide/tools/IDETools.h - The external tools the IDE runs (toolchains,
 * D-013, D-042): what each one is, and where it is on this machine.
 *
 * A tool (IDEToolInfo) is a set of host programs installed together under a
 * root directory: Open Watcom's root holds "binl64/wcl", "h/", "lib286/".
 * Its description says which directory holds the programs on each host,
 * which program proves an installation, the environment its programs need
 * ("WATCOM=${root}"), how the IDE reads what they say (its diagnostics'
 * rules) and, for an assembler that writes no dependency file, its
 * directives that read files. The descriptions are the catalog's files
 * (IDECatalog, D-097): RIDE51's and the user's; the IDE's code names none.
 *
 * A tool that comes with RIDE51 (`bundled`: z51c) is only ever beside the
 * IDE's own program. Any other, (D-042), in this order:
 *   1. the path the user configured for it ("tools.json" of the IDE's
 *      configuration: {"format": 1, "tools": {"openwatcom": {"path":
 *      "..."}}}); a configured path that holds no installation is an
 *      error, never skipped;
 *   2. installed by the IDE: "<program dir>/tools/<id>/" (D-029);
 *   3. installed by the user on the system: the tool's own variable
 *      (WATCOM) or its program found in PATH (its root is the directory
 *      above).
 *
 * Environment templates (core/template.h) may use ${root}, ${bin},
 * ${env:NAME} (this process's variable; empty when unset) and ${pathsep}
 * (the host's separator of PATH lists).
 *
 * The description is also the IDE's catalog (D-054): the version offered,
 * what the tool is, its licence, and per host the archive to download
 * (IDEToolDownload), which IDEToolInstall installs into tools/<id> with a
 * manifest (IDE_TOOL_MANIFEST) of what it put there. A library of the
 * catalog (IDELibrary) is a tool too: what is installed.
 *
 * Limits: the configured paths are kept in tools.json (written whole by
 * setConfiguredPath; keys it does not know are not kept); the catalog is
 * read once, when the IDE starts.
 * Ownership: owns its configured paths; the descriptions are the
 * catalog's. Thread-safety: UI thread only; locate() reads files and the
 * environment.
 */
#ifndef IDE_TOOLS_TOOLS_H
#define IDE_TOOLS_TOOLS_H

#include "core/status.h"
#include "core/str.h"
#include "ide/build/IDEDiagnostics.h"
#include "ui/UIString.h"
#include "ui/UIStringList.h"

/* Where a tool was found. */
enum IDEToolSource {
    IDE_TOOL_CONFIGURED,   /* the path the user gave */
    IDE_TOOL_INSTALLED,    /* <program dir>/tools/<id>, installed by the IDE */
    IDE_TOOL_SYSTEM,       /* the user's own installation (variable or PATH) */
    IDE_TOOL_BUNDLED,      /* comes with RIDE51: beside the IDE's program (z51c) */
    IDE_TOOL_SOURCE_COUNT
};

/* The file IDEToolInstall leaves in tools/<id>: the version installed and
 * every file and directory it put there. */
#define IDE_TOOL_MANIFEST "ride51-tool.json"

enum IDEToolArchiveFormat {
    IDE_TOOL_TAR_XZ,
    IDE_TOOL_TAR_GZ,
    IDE_TOOL_ZIP,
    IDE_TOOL_ARCHIVE_FORMATS
};

/* A tool's archive for one host, as the IDE offers it (D-054). */
struct IDEToolDownload {
    const char          *url;       /* https:// */
    const char          *sha256;    /* 64 lowercase hexadecimal digits */
    uint64_t             size;      /* bytes */
    IDEToolArchiveFormat format;
    const char          *root;      /* the archive's directory that is the tool's root; "": all */
    /* What of it is installed, NULL-terminated: "binl64/" (a directory and
     * all below it) or "license.txt" (a file); NULL: everything. */
    const char *const   *keep;
};

/* The directory of a tool's programs on one host ("linux-x64", CORE_HOST_ID;
 * "*": every host, a library's DOS code), and the archive the IDE installs it
 * from there (NULL: none offered). */
struct IDEToolHost {
    const char            *host;
    const char            *bin;       /* relative to the tool's root; "": the root */
    const char            *program;   /* its name here when not the tool's, or NULL */
    const IDEToolDownload *download;
};

/* A directive of an assembler that reads a file: its word ("include") and whether that
 * file's own lines are read too (a source; a binary's are not). */
struct IDEIncludeDirective {
    const char *word;
    bool        nested;
};

/* What starts an assembler's line before its directive: nothing (MASM), any word in the
 * first column (SjASMPlus), or a word marked as a label: "name:" or ".name" (z80asm, whose
 * directives may start in the first column). */
enum IDEIncludeLabels {
    IDE_LABELS_NONE,
    IDE_LABELS_FIRST_COLUMN,
    IDE_LABELS_MARKED
};

/* An assembler's lines that read files (IDEBuildRecord::scanIncludes). */
struct IDEIncludeDirectives {
    const IDEIncludeDirective *words;
    int                   count;
    IDEIncludeLabels      labels;
};

struct IDEToolInfo {
    const char *id;                  /* "openwatcom": its tools/ and tools.json name */
    const char *name;                /* "Open Watcom C/C++" */
    const char *platforms;           /* the platforms it builds for, ';' between: "msdos",
                                      * "zxspectrum;amstradcpc" (IDEToolchains) */
    const char *program;             /* in bin, without the host's suffix: proves it is there */
    const char *rootVariable;        /* set by the tool's own installer; NULL: none */
    const IDEToolHost *hosts;
    int                hostCount;
    const char *const *environment;  /* "NAME=template", NULL-terminated; NULL: none */
    /* The catalog (D-054) */
    const char *version;             /* offered: "2.0 (2026-11-01 build)" */
    const char *description;
    const char *license;             /* its name */
    const char *licenseUrl;
    const char *homeUrl;
    /* Comes with RIDE51 (z51c): its program is beside the IDE's, never
     * configured, downloaded or found elsewhere. */
    bool        bundled;
    /* A library of the catalog (IDELibrary: Allegro): `program` is a file of it
     * in `bin` ("liballeg.a", no host's suffix), the same archive on every host,
     * never looked for in PATH; its library's description says which toolchains
     * link it and what it needs. */
    bool        library;
    /* How the IDE reads what its programs say (its rules; the tool's id is the
     * format's, IDEDiagnosticParser::setFormat). */
    const IDEDiagnosticFormat *diagnostics;
    /* Its directives that read files, for its steps whose dependencies the IDE
     * reads (IDE_DEPENDENCIES_SCAN); NULL: none. */
    const IDEIncludeDirectives    *includes;
    /* How the header directories its compiler searches by itself are read (IDEToolIncludes,
     * D-116: "z88dk-config", "gcc", "env:INCLUDE"); NULL: it has none, or its toolchain's
     * "includes" give them. */
    const char                *includesFrom;
    int                        order;   /* the catalog's order of its lists */
};

/* A tool found: its root and its programs' directory. */
struct IDEToolLocation {
    const IDEToolInfo *tool;
    UIString           root;
    UIString           bin;
    IDEToolSource      source;
};

class IDETools {
public:
    /* `configFile`: the IDE's tools.json (it may not exist); `installDir`:
     * where the IDE installs tools (<program dir>/tools). */
    IDETools(const char *configFile, const char *installDir);
    virtual ~IDETools();

    /* The catalog's tools (IDECatalog::instance()), in its order. */
    static int                count();
    static const IDEToolInfo &at(int index);
    static const IDEToolInfo *find(const char *id);
    /* Whether `tool` builds for `platform`. */
    static bool               buildsFor(const IDEToolInfo &tool, const char *platform);
    /* "configured", "installed by RIDE51", "installed on the system". */
    static const char        *sourceName(IDEToolSource source);
    /* `tool`'s entry for this host (CORE_HOST_ID, else "*"), or NULL. */
    static const IDEToolHost *host(const IDEToolInfo &tool);
    /* The program that proves `tool` is installed, as it is named on this host (the host's
     * own name, else tool.program), without its suffix. */
    static const char        *program(const IDEToolInfo &tool);
    /* What follows the program's name on this host: ".exe" on Windows, "" for a library. */
    static const char        *suffix(const IDEToolInfo &tool);

    /* <program dir>/tools: where the IDE installs tools. */
    const char *installDir() const { return _installDir.cStr(); }
    /* The version the IDE installed in tools/<id>, from its manifest; false
     * if the IDE did not install it there (nothing, or put by hand). */
    bool installedVersion(const IDEToolInfo &tool, UIString *version) const;

    /* Reads the configured paths. A file that cannot be used leaves none
     * configured and says why in `err` (also kept in loadProblem()). */
    bool            load(CoreError *err);
    const UIString &loadProblem() const { return _loadProblem; }
    /* The path configured for tool `id`, empty if none. */
    const char     *configuredPath(const char *id) const;
    /* Configures `path` for tool `id` ("": none, the IDE looks for it
     * again) and saves tools.json. */
    bool            setConfiguredPath(const char *id, const char *path, CoreError *err);
    /* Whether `root` holds `tool`'s program for this host. */
    bool            rootHolds(const IDEToolInfo &tool, const char *root) const;

    /* Finds `tool` (see the header for the order). False with `err` saying
     * where it looked when it is nowhere. */
    bool locate(const IDEToolInfo &tool, IDEToolLocation *out, CoreError *err) const;
    /* The environment a found tool's programs run with ("NAME=value"),
     * appended to `out`. */
    bool environment(const IDEToolLocation &location, UIStringList *out, CoreError *err) const;

protected:
    /* This process's environment variable `name` (tests replace it). */
    virtual bool variable(const char *name, CoreStrBuf *out) const;

private:
    UIString     _configFile;
    UIString     _installDir;
    UIString    *_configured;   /* the path of each tool, by index; "" = none */
    UIString     _loadProblem;

    struct EnvironmentLookup;

    static bool lookupVariable(CoreStr name, CoreStrBuf *out, void *user);
    bool holds(const IDEToolInfo &tool, const char *root, IDEToolLocation *out) const;
    bool fromVariable(const IDEToolInfo &tool, IDEToolLocation *out) const;
    bool fromPath(const IDEToolInfo &tool, IDEToolLocation *out) const;

    IDETools(const IDETools &);
    IDETools &operator=(const IDETools &);
};

#endif /* IDE_TOOLS_TOOLS_H */
