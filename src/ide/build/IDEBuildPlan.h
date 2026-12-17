/*
 * ide/build/IDEBuildPlan.h - What a build runs (05 §5, D-053, D-055): from
 * a request and its resolved settings, the commands of the toolchain's
 * steps, ready to run.
 *
 * IDEBuildRequest is what to build: a project's program for one of its
 * targets in one of its build configurations (its sources found in its
 * source directories, recursively, without its build and dist directories
 * nor hidden ones; its files under build/<target>/<config>, the program in
 * <dist>/<target>, D-053, D-093),
 * or a loose file, a file outside a project (D-043: a project of that one
 * file in its own directory, with the defaults and the platform's globals:
 * its objects in .obj/ beside it, the program beside it), which only the
 * documents' analysis plans: it is never built (D-104).
 *
 * IDEBuildPlan::make() takes the toolchain the `toolchain` setting names
 * and plans, in order: a COMPILE step for each source a step of it takes
 * (headers and other files are left alone; the libraries' sources too, but where the
 * project has its own of the same name; first those whose step makes a file others read,
 * its `readBy`, a dependency of theirs and no object), each followed by the THEN
 * steps after it in the profile whose `when` holds (each reads what the one
 * before wrote: PVSnesLib's C goes through 816-tcc, 816-opt, constify and
 * wla-65816), then the LINK step over their objects (the last of each
 * chain); or the PROGRAM step from one file: the source a line of the
 * toolchain's `entry` is in (Z51: `fn main(`, the only one among the
 * step's sources), else the project's `main`; a loose file is itself. A source's object keeps
 * the source's place under the objects' directory (obj/sub/x.obj for
 * src/sub/x.c, relative to the project's directory; ext/<its absolute
 * path> for one outside it), so names never clash. Every command runs in
 * the project's directory. What stops the build is told in problems():
 * an unknown toolchain, a setting the toolchain cannot build with, a
 * requirement not met, no source or no main (or two sources with an entry
 * line), the resources' problems (IDEProjectResources), a tool not found
 * (missingTool(), which the IDE offers to install).
 *
 * Limits: a source listed twice by two source directories is built twice;
 * no per-file settings. Ownership: owns its steps. Thread-safety: none.
 */
#ifndef IDE_BUILD_BUILD_PLAN_H
#define IDE_BUILD_BUILD_PLAN_H

#include "ide/build/IDEToolchains.h"
#include "ide/config/IDESettings.h"

class IDEProject;

class IDEBuildRequest {
public:
    IDEBuildRequest() : loose(false) {}

    IDEResolvedConfig config;
    UIString          dir;        /* the project's: relative paths, the commands' directory */
    UIString          name;       /* the program's ("cosmic") */
    UIString          label;      /* what the build says it builds: "cosmic (dos | debug)" */
    bool              loose;      /* a loose file, not a project */
    UIStringList      sources;    /* absolute, sorted */
    UIString          main;       /* absolute; "" if none */
    UIString          build;      /* ${build} */
    UIString          objects;    /* ${objects} */
    UIString          dist;       /* where the program and resources go; "" if nowhere */
    UIStringList      copyFrom;   /* the resources copied into `dist` (absolute) */
    UIStringList      copyTo;     /* each one's place there (relative) */
    UIString          module;     /* Z51's resources' module (IDEProjectResources), written
                                     in `build`; "" if none */
    UIStringList      resourceProblems;   /* why the resources cannot be built */
    UIStringList      includes;   /* absolute directories after build.includeDirs: the
                                     resources' (INCBIN, D-053) and the module's */

    /* Target `target` of `project` in build configuration `config`, over its platform's
     * `globals`. */
    void forProject(const IDEProject &project, int config, int target,
                    const IDESettingsLayer *globals);
    /* The loose file `path` (absolute) of `platform`, over `globals`. */
    void forFile(const char *path, const char *platform, const IDESettingsLayer *globals);
    /* Where `module` is written (`build`'s res.z51), into `out`. */
    void modulePath(UIString *out) const;
};

struct IDEPlannedStep {
    const IDEToolchainStep *step;
    const IDEToolInfo      *tool;
    IDEToolLocation         location;      /* where its tool was found */
    UIStringList            arguments;     /* the program first */
    UIStringList            environment;   /* "NAME=value" added to the IDE's */
    UIString                workingDir;
    UIString                source;        /* COMPILE, PROGRAM: what it builds */
    UIString                output;        /* the object or the program */
    UIString                depfile;       /* IDE_DEPENDENCIES_MAKE: where the tool writes it */
    UIStringList            inputs;        /* what it reads: its source, or the objects */
    UIString                lines;         /* the source's lines it writes for the debugger,
                                              read with the profile's lineFormat; "" if none */
    UIString                list;          /* LINK: the file of its inputs, written before it
                                              runs (IDEToolchainStep::list); "" if none */
    UIStringList            listLines;     /* that file's lines */
    const char             *readBy;        /* its chain's compile step's readBy: what it makes
                                              others read; NULL: its chain is linked */
};

class IDEBuildPlan {
public:
    struct Context;   /* what its templates name (internal) */

    IDEBuildPlan();
    ~IDEBuildPlan();

    /* Plans `request` with the tools `tools` finds. False if it cannot be
     * built: problems() says why. */
    bool make(const IDEBuildRequest &request, const IDETools &tools);

    const IDEToolchain   *toolchain() const { return _toolchain; }
    int                   count() const { return (int)_steps.count; }
    const IDEPlannedStep &at(int index) const;
    /* Where its commands run, unless a step says otherwise: the project's directory. */
    const UIString       &dir() const { return _dir; }
    /* The toolchain's program; and the program Run and Debug take: the same, or what the
     * IDE makes of it (conversion(): the Spectrum's .trd of the toolchain's .tap). */
    const UIString       &output() const { return _output; }
    const UIString       &program() const { return _program; }
    const IDEProgramConversion *conversion() const { return _conversion; }
    /* Where the conversion's program loads (its `address` setting, or its default). */
    uint32_t              conversionAddress() const { return _conversionAddress; }
    const UIString       &symbols() const { return _symbols; }   /* "" if none */
    const UIString       &lines() const { return _lines; }       /* "" if none */
    /* The toolchain's runtime for these settings: files that go with the
     * program (absolute). */
    const UIStringList   &runtime() const { return _runtime; }
    const UIStringList   &problems() const { return _problems; }
    /* The first tool that was not found, or NULL. */
    const IDEToolInfo    *missingTool() const { return _missing; }
    /* Every file the plan's steps and the IDE write (objects, their dependency and line
     * files, the program, its conversion, symbols and lines), absolute, each once: what
     * Clean removes besides the objects' directory. */
    void                  outputs(UIStringList *out) const;

    /* Where `toolchain`'s own headers are with its tool at `location`,
     * appended to `out` (for the editor's analysis, D-046). */
    static void includeDirs(const IDEToolchain &toolchain, const IDEToolLocation &location,
                            UIStringList *out);
    /* Where the headers of the libraries of the catalog `config` links are (those `tools`
     * finds), appended to `out` once each (the editor's too). */
    static void libraryIncludeDirs(const IDEResolvedConfig &config, const IDETools &tools,
                                   UIStringList *out);

private:
    const IDEToolchain *_toolchain;
    CoreArray           _steps;   /* IDEPlannedStep* */
    UIString            _dir;
    UIString            _output;
    UIString            _program;
    const IDEProgramConversion *_conversion;
    uint32_t            _conversionAddress;
    UIString            _symbols;
    UIString            _lines;
    UIStringList        _runtime;
    UIStringList        _problems;
    const IDEToolInfo  *_missing;

    void clear();
    void problem(const char *text);
    bool checkSettings(Context &c);
    void planRuntime(Context &c, const IDEBuildRequest &request);
    bool locateLibraries(Context &c, const IDETools &tools);
    bool locateTools(Context &c, const IDETools &tools);
    void planSources(Context &c, const UIStringList &sources, const char *assembler);
    void librarySources(Context &c, UIStringList *sources);
    IDEPlannedStep *addStep(Context &c, const IDEToolchainStep &step);
    bool commandOf(Context &c, IDEPlannedStep &planned, const UIStringList *objects);
    bool programSource(const IDEBuildRequest &request, const IDEToolchainStep &program,
                       UIString *out);

    IDEBuildPlan(const IDEBuildPlan &);
    IDEBuildPlan &operator=(const IDEBuildPlan &);
};

#endif /* IDE_BUILD_BUILD_PLAN_H */
