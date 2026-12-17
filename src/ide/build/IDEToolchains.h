/*
 * ide/build/IDEToolchains.h - Toolchain profiles (05 §1, §7, §8; D-043,
 * D-053, D-055, D-097): how a platform's tools turn a program's sources
 * into the program.
 *
 * A profile is data, read from the catalog's files (IDECatalog: RIDE51's
 * and the user's; the IDE's code names no compiler). Its steps are
 * commands of its tools:
 *   - COMPILE: one source file whose name matches the step's patterns
 *     into one object (wcc for *.c; wasm or NASM for *.asm, the one the
 *     `assembler` setting names);
 *   - LINK: every object into the program (wlink);
 *   - PROGRAM: the whole program from the project's `main` file and what
 *     it includes (NASM -f bin).
 * A step's command line is its command, then what the settings say
 * (options: rows of setting, value and arguments; a list setting gives
 * the arguments once per item, ${item}; a string setting once per word),
 * then its inputs (LINK: once per object), then its `after` rows. Each of
 * these is a line of words separated by blanks, each word a template: it
 * is split before it is expanded, so a value with blanks stays one
 * argument. A row whose setting is "$libraries.compile" or
 * "$libraries.link" is where the libraries of the catalog the project
 * chose (build.libraries; IDELibraries) give theirs. How a step knows the
 * files a source includes: the tool writes them as make does
 * (${depfile}), or the IDE reads its tool's directives (IDEIncludeDirectives),
 * or nothing.
 * A choice or true/false setting that a step's options name must have a
 * row for its value, or the profile cannot build with it (a 286 in
 * protected mode); requirements say which values need which others (a
 * .COM needs the small memory model), the profile's and its platform's (a
 * TR-DOS disk needs the Pentagon). A step or a row may be for some values
 * only (`when`, IDEToolchains::holds: wcc in real mode, wcc386 in
 * protected mode; -3s when a library chosen has the trait "stack-calls").
 * A link step's runtime is the files that go with the program (DOS/4GW's
 * DOS4GW.EXE): copied beside it, and into the dist directory with it.
 * A program may be made by the IDE from the toolchain's (a conversion,
 * D-060, D-080): the Spectrum's .trd, .dsk or .tzx (zx.output) from the .tap
 * the toolchain builds (fmt_zx_tap_disk: a TR-DOS disk the Pentagon
 * boots, a +3DOS disk the +3's Loader boots), its platform's; or one a
 * profile names (z88dk's CPC disk); ${output} is then the toolchain's
 * file. A conversion's engine is code (a file format), named by its id.
 *
 * Variables of the templates (core/template.h): ${bin}, ${root} and
 * ${exe} (the step's tool, as found; in a library's arguments, the
 * library's), ${program} (its program's name on this host: asm6f_64 on
 * Windows); ${source}, ${sourceDir}, ${sourceName} (its file's name),
 * ${stem}, ${object}, ${objectDir} and ${depfile} (a source's); ${main}
 * (the project's main file); ${build} (where the build puts its files),
 * ${objects} (its objects' directory), ${name} (the program's), ${output},
 * ${symbols}, ${lines} (the step's own when it has them, else the
 * profile's); ${item} (in options); and any setting by its key
 * (${dos.format}). An argument that expands to nothing is left out.
 *
 * The platforms (their ids and names, their requirements and conversions)
 * are the IDE's: each is an emulator of its own.
 * Limits: the catalog is read once, when the IDE starts.
 * Thread-safety: the catalog is constant once read.
 */
#ifndef IDE_BUILD_TOOLCHAINS_H
#define IDE_BUILD_TOOLCHAINS_H

#include "core/status.h"
#include "ide/config/IDESettings.h"
#include "ide/tools/IDETools.h"

enum IDEStepKind {
    IDE_STEP_COMPILE,
    IDE_STEP_LINK,
    IDE_STEP_PROGRAM,
    IDE_STEP_THEN      /* goes on with the COMPILE, LINK (or THEN) step before it in the
                          profile: what that one wrote, ${input}, is what this one reads; after
                          a link, the last writes the program and the others their `object` */
};

/* How a step knows what a source includes. */
enum IDEDependencies {
    IDE_DEPENDENCIES_NONE,
    IDE_DEPENDENCIES_MAKE,   /* the tool writes ${depfile} as make reads it */
    IDE_DEPENDENCIES_SCAN    /* the IDE reads the source's directives (its tool's includes) */
};

/* A row of a step's options: what setting `setting` with value `value`
 * adds. `value`: a choice's value, "true" or "false"; NULL: every value
 * (a list's items and a string's words, each as ${item}). `when`: only
 * while other settings say so (IDEToolchains::holds: Open Watcom's
 * processor with the stack's convention when a library needs it); NULL:
 * always. A setting that starts with '$' is a place, not a setting
 * (IDE_LIBRARIES_COMPILE, IDE_LIBRARIES_LINK). */
struct IDEToolchainOption {
    const char *setting;
    const char *value;
    const char *arguments;   /* words; "" adds none */
    const char *when;
};

/* A LINK step's file of objects (IDEToolchainStep::list), written by the IDE before it
 * runs: `head` (NULL: none), a line of `line` per object (${object}), then the words of the
 * rows `after`, a line each. `file`: where, a template. */
struct IDEToolchainList {
    const char               *file;
    const char               *head;
    const char               *line;
    const IDEToolchainOption *after;
};

struct IDEToolchainStep {
    IDEStepKind               kind;
    const char               *sources;     /* file patterns, ';' between: "*.c"; COMPILE: what it
                                              compiles; PROGRAM: what its main file is */
    const char               *assembler;   /* COMPILE: only with this `assembler`; NULL: any */
    const char               *tool;        /* IDEToolInfo id */
    const char               *command;     /* words: the program and fixed arguments */
    const IDEToolchainOption *options;     /* ends with a NULL setting */
    const char               *inputs;      /* words after the options; LINK: once per object */
    IDEDependencies           dependencies;
    const char               *verb;        /* what the build says it does: "Compiling" */
    const char               *when;        /* only then (IDEToolchains::holds); NULL: always */
    /* LINK, PROGRAM: files that go with the program, rows whose arguments
     * are a file of the step's tool ("${root}/binw/dos4gw.exe"); NULL: none. */
    const IDEToolchainOption *runtime;
    /* Rows whose arguments go after the inputs (a linker's libraries: GNU ld takes from an
     * archive only what the objects before it need); NULL: none. */
    const IDEToolchainOption *after;
    /* Where it runs, a template ("${sourceDir}": z80asm names its outputs after the source
     * it is given); NULL: the project's directory. */
    const char               *workingDir;
    /* COMPILE, PROGRAM: the file of the source's lines it writes for the debugger, read with
     * the profile's lineFormat and the source ("${objectDir}/${stem}.lis": z80asm's listing;
     * asm6f's, which does not name its source); NULL: none. */
    const char               *lines;
    /* COMPILE, THEN: the file it writes, a template ("${objectDir}/${stem}.ps": a file the
     * next THEN step reads); NULL: the profile's object. The last step of a chain writes
     * the object the link takes. */
    const char               *object;
    /* LINK: the file of the objects it links (WLA-DX's linkfile), its inputs then naming
     * it (${list}) once; NULL: the inputs once per object. */
    const struct IDEToolchainList *list;
    /* COMPILE: file patterns of the sources whose steps read what its chain makes, instead
     * of the link (SGDK's rom_head.c made into the header sega.s takes in): its chain is
     * planned before the others and its last file is one of their inputs; NULL: linked. */
    const char               *readBy;
};

/* The places of the libraries' arguments in a step's rows (IDEToolchainOption::setting). */
#define IDE_LIBRARIES_COMPILE "$libraries.compile"
#define IDE_LIBRARIES_LINK    "$libraries.link"

/* `setting` = `value` needs `needs` = `needsValue` ("!none": anything but none); else
 * `why`. */
struct IDEToolchainRequirement {
    const char *setting;
    const char *value;
    const char *needs;
    const char *needsValue;
    const char *why;
};

/* What a conversion is given: the toolchain's program, the program's name (its file's
 * stem) and where it loads (the conversion's `address` setting, or its default). */
struct IDEConversionInput {
    const uint8_t *data;
    size_t         size;
    const char    *name;
    uint32_t       address;
};

/* A conversion's engine: a file format's code, named by the catalog's files ("amsdos-disk"). */
typedef CoreStatus (*IDEConvertFn)(const IDEConversionInput &in, uint8_t **out, size_t *outSize,
                                   CoreError *error);

/* A program the IDE makes from what the toolchain builds: when `setting` is `value`, the
 * toolchain's program has extension `built` and `convert` makes the program (extension
 * `value`) of it. A platform's (every toolchain's), or a profile's. */
struct IDEProgramConversion {
    const char *platform;    /* a platform's: its id; a profile's: NULL */
    const char *setting;
    const char *value;
    const char *built;
    const char *verb;        /* what the build says it does: "Making a TR-DOS disk" */
    IDEConvertFn convert;
    const char *address;     /* the setting saying where the program loads, or NULL */
    uint32_t    defaultAddress;   /* when it is empty */
};

/* The most steps a profile has. */
#define IDE_TOOLCHAIN_MAX_STEPS 16

/* What a new project of a profile starts with (New project, D-055): its first source `main`
 * (relative to the project), the text of file `templateFile` (absolute: the catalog's
 * templates/), its other files (`files`: each a path relative to the project and its
 * template's absolute path, NULL after the last; NULL: none: a linker's configuration), and
 * the project's settings it needs (a JSON object's text). */
struct IDEToolchainStarter {
    const char        *main;
    const char        *templateFile;
    const char *const *files;
    const char        *settings;
};

struct IDEToolchain {
    const char                    *id;        /* "openwatcom": the `toolchain` setting's value */
    const char                    *name;      /* "Open Watcom C/C++" */
    const char                    *platform;  /* "msdos" */
    const IDEToolchainStep        *steps;
    int                            stepCount;
    const IDEToolchainRequirement *requirements;   /* ends with a NULL setting */
    const char                    *object;    /* a source's object: "${objectDir}/${stem}.obj" */
    const char                    *output;    /* "${build}/${name}.${dos.format}" */
    const char *const             *includes;  /* its headers ("${root}/h"), NULL-terminated */
    const char                    *symbols;   /* the program's names (debugging), or NULL */
    const char                    *symbolFormat;   /* IDESymbols reader id */
    const char                    *lines;     /* its source lines (debugging), or NULL */
    const char                    *lineFormat;
    /* "NAME=template" for every step's tool, after the tool's own; NULL-terminated, or NULL. */
    const char *const             *environment;
    /* "name=text": what its templates name ${name} ("target=+sms -subtype=gamegear");
     * NULL-terminated, or NULL. */
    const char *const             *variables;
    /* PROGRAM: a regular expression (core/regex) of the line that makes a source the one the
     * program starts in (^\s*fn\s+main\s*\( for Z51), the project's sources of the step
     * searched for it; NULL: the project's `main` names it (an assembler's program starts at
     * its first byte, nothing in a source says which one). */
    const char                    *entry;
    const char                    *entryName;   /* what users call it: "fn main()" */
    const IDEProgramConversion    *conversions;   /* its own, before its platform's */
    int                            conversionCount;
    IDEToolchainStarter            starter;     /* main NULL: a new project has no source */
    int                            order;       /* the catalog's: the platform's first is
                                                 * its default */
};

class IDEToolchains {
public:
    /* The catalog's profiles (IDECatalog::instance()), in its order. */
    static int                 count();
    static const IDEToolchain &at(int index);
    /* Platform `platform`'s toolchain `id` (the same tools may make one for each platform). */
    static const IDEToolchain *find(const char *platform, const char *id);
    /* The toolchain named after `tool` (the first platform's), else the first whose steps run
     * it, or NULL. */
    static const IDEToolchain *ofTool(const IDEToolInfo &tool);

    /* Whether `platform` is in `list` (platform ids, ';' between). */
    static bool        inList(const char *list, const char *platform);
    /* The name of platform `id` ("msdos": "MS-DOS"); `id` if unknown. */
    static const char *platformName(const char *id);
    /* The short name of platform `id` ("zxspectrum": "zx"), as its settings, its Z51
     * library and its resources' folders (res-zx) have it; `id` if unknown. */
    static const char *platformShortName(const char *id);
    /* The language id of platform `id`'s assembly ("z80asm", IDELanguages); NULL if unknown. */
    static const char *platformAssembly(const char *id);
    static bool        isPlatform(const char *id);
    /* The platforms, in the IDE's order: their ids. */
    static int         platformCount();
    static const char *platformId(int index);
    /* `platform`'s profiles, in order (at most `max` in `out`); how many. */
    static int platformToolchains(const char *platform, const IDEToolchain **out, int max);
    /* The assemblers `platform`'s profiles offer, each once (`max`). */
    static int platformAssemblers(const char *platform, const char **out, int max);
    /* The tools of `platform` (IDEToolInfo::platform), in the catalog's
     * order (`max`): also those no profile runs yet. */
    static int platformTools(const char *platform, const IDEToolInfo **out, int max);

    /* Whether a step of `toolchain` takes `path` (its sources' patterns). */
    static bool        builds(const IDEToolchain &toolchain, const char *path);
    /* The platform a loose file `path` is built for: `preferred` (the global selector's) when
     * one of its profiles takes it, else the first platform with one that does (a .z51 the
     * Spectrum's); `preferred` when none does. */
    static const char *platformFor(const char *path, const char *preferred);

    /* Whether `patterns` (';' between) match `path`'s name, ignoring case. */
    static bool matches(const char *patterns, const char *path);
    /* The step of `toolchain` that compiles `path` with `assembler`, or
     * NULL (a header, a file of no step). `config` decides the steps'
     * `when`; NULL: the first step whatever its `when`. */
    static const IDEToolchainStep *compileStep(const IDEToolchain &toolchain, const char *path,
                                               const char *assembler,
                                               const IDEResolvedConfig *config);
    /* The conversion `toolchain`'s programs take under `config`, or NULL. */
    static const IDEProgramConversion *conversion(const IDEToolchain &toolchain,
                                                  const IDEResolvedConfig &config);
    /* Its step of `kind` (LINK, PROGRAM), or NULL. */
    static const IDEToolchainStep *step(const IDEToolchain &toolchain, IDEStepKind kind,
                                        const IDEResolvedConfig *config);
    /* Whether `toolchain` builds the program from the file the project's `main` names: a
     * PROGRAM step (under `config`, as step() takes it) and no `entry` to find it by. */
    static bool                    usesMain(const IDEToolchain &toolchain,
                                            const IDEResolvedConfig *config);
    /* Whether a `when` holds for `config`: conditions separated by blanks, each holding:
     * "setting=value" ("setting=!value": any value but that one), "trait:name" (a library the
     * project chose has the trait for its toolchain, IDELibraries::hasTrait; "!trait:name":
     * none has); NULL holds always. */
    static bool holds(const char *when, const IDEResolvedConfig *config);
    /* Whether option `row` says something for a setting's `value` (a row
     * without a value takes any; a choice's or a flag's by its value). */
    static bool optionTakes(const IDEToolchainOption &row, const CoreJsonValue &value);
    /* Whether `row` adds its arguments under `config`: its setting is there, the row takes
     * its value and its `when` holds. */
    static bool applies(const IDEToolchainOption &row, const IDEResolvedConfig &config);
    /* The requirements of `platform` (every profile's), ending with a NULL setting. */
    static const IDEToolchainRequirement *platformRequirements(const char *platform);
    /* The conversion engine `id` ("amsdos-disk"), or NULL. */
    static IDEConvertFn                   converter(const char *id);
};

#endif /* IDE_BUILD_TOOLCHAINS_H */
