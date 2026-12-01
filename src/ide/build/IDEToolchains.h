/*
 * ide/build/IDEToolchains.h - Toolchain profiles (05 §1, §7; D-043, D-053,
 * D-055): how a platform's tools turn a program's sources into the
 * program.
 *
 * A profile is data. Its steps are commands of its tools:
 *   - COMPILE: one source file whose name matches the step's patterns
 *     into one object (wcc for *.c; wasm or NASM for *.asm, the one the
 *     `assembler` setting names);
 *   - LINK: every object into the program (wlink);
 *   - PROGRAM: the whole program from the project's `main` file and what
 *     it includes (NASM -f bin).
 * A step's command line is its command, then what the settings say
 * (options: rows of setting, value and arguments; a list setting gives
 * the arguments once per item, ${item}; a string setting once per word),
 * then its inputs (LINK: once per object). Each of these is a line of
 * words separated by blanks, each word a template: it is split before it
 * is expanded, so a value with blanks stays one argument. How a step knows the files a
 * source includes: the tool writes them as make does (${depfile}), or the
 * IDE reads MASM's `include` lines, or nothing.
 * A choice or true/false setting that a step's options name must have a
 * row for its value, or the profile cannot build with it (a 286 in
 * protected mode); requirements say which values need which others (a
 * .COM needs the small memory model). A step may be for one value of a
 * setting only (`when`: wcc in real mode, wcc386 in protected mode).
 * A link step's runtime is the files that go with the program (DOS/4GW's
 * DOS4GW.EXE): copied beside it, and into the dist directory with it.
 * A program may be made by the IDE from the toolchain's (a conversion,
 * D-060, D-080): the Spectrum's .trd or .dsk (zx.output) from the .tap
 * the toolchain builds (fmt_zx_tap_disk: a TR-DOS disk the Pentagon
 * boots, a +3DOS disk the +3's Loader boots); ${output} is then the
 * toolchain's file.
 *
 * Variables of the templates (core/template.h): ${bin}, ${root} and
 * ${exe} (the step's tool, as found); ${source}, ${sourceDir},
 * ${sourceName} (its file's name), ${stem}, ${object},
 * ${objectDir} and ${depfile} (a source's); ${main} (the project's main
 * file); ${build} (where the build puts its files), ${objects} (its
 * objects' directory), ${name} (the program's), ${output}, ${symbols};
 * ${item} (in options); ${root:<tool>} (the root of another tool, a
 * library the options use: ${root:allegro}; the build finds it, and names
 * it as missing when it is not installed); and any setting by its key
 * (${dos.format}). An argument that expands to nothing is left out.
 *
 * Limits: built-in profiles only (user profiles, 13 §1, later); profiles:
 * Open Watcom for DOS in real mode and in protected mode with DOS/4GW or
 * PMODE/W (C, C++, wasm or NASM, wlink), DJGPP (GCC: C, C++, GNU as or
 * NASM's COFF objects) and NASM alone; for the Spectrum,
 * Z51 (z51, RIDE51's own), SjASMPlus (its source saves the program,
 * D-064) and z88dk (C with sccz80 or zsdcc and z80asm's assembler, D-066).
 * A profile may set environment variables for its tools, templates of the
 * plan's (z88dk: TMPDIR=${objects}, so zcc's temporary files stay in the
 * project, D-029).
 * Thread-safety: the tables are constant.
 */
#ifndef IDE_BUILD_TOOLCHAINS_H
#define IDE_BUILD_TOOLCHAINS_H

#include "core/status.h"
#include "ide/config/IDESettings.h"
#include "ide/tools/IDETools.h"

enum IDEStepKind {
    IDE_STEP_COMPILE,
    IDE_STEP_LINK,
    IDE_STEP_PROGRAM
};

/* How a step knows what a source includes. */
enum IDEDependencies {
    IDE_DEPENDENCIES_NONE,
    IDE_DEPENDENCIES_MAKE,           /* the tool writes ${depfile} as make reads it */
    IDE_DEPENDENCIES_MASM_INCLUDES,  /* the IDE reads the source's `include` lines */
    IDE_DEPENDENCIES_SJASMPLUS_INCLUDES,  /* ... its INCLUDE and INCBIN lines */
    IDE_DEPENDENCIES_Z80ASM_INCLUDES      /* ... z88dk's z80asm's INCLUDE and BINARY lines */
};

/* A row of a step's options: what setting `setting` with value `value`
 * adds. `value`: a choice's value, "true" or "false"; NULL: every value
 * (a list's items and a string's words, each as ${item}). `when`: only
 * while other settings say so (IDEToolchains::holds: Open Watcom's
 * processor with the stack's convention when a library needs it); NULL:
 * always. */
struct IDEToolchainOption {
    const char *setting;
    const char *value;
    const char *arguments;   /* words; "" adds none */
    const char *when;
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
    const char               *diagnostics; /* IDEDiagnosticFormat id */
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
    /* COMPILE: the file of the source's lines it writes for the debugger, read with the
     * profile's lineFormat ("${objectDir}/${stem}.lis": z80asm's listing); NULL: none. */
    const char               *lines;
};

/* `setting` = `value` needs `needs` = `needsValue` ("!none": anything but none); else
 * `why`. */
struct IDEToolchainRequirement {
    const char *setting;
    const char *value;
    const char *needs;
    const char *needsValue;
    const char *why;
};

/* A program the IDE makes from what the toolchain builds: when `setting` is `value`, the
 * toolchain's program has extension `built` and `convert` makes the program (extension
 * `value`) of it. */
/* What a conversion is given: the toolchain's program, the program's name (its file's
 * stem) and where it loads (the conversion's `address` setting, or its default). */
struct IDEConversionInput {
    const uint8_t *data;
    size_t         size;
    const char    *name;
    uint32_t       address;
};

struct IDEProgramConversion {
    const char *platform;
    const char *toolchain;   /* only its programs (NULL: every toolchain's of the platform) */
    const char *setting;
    const char *value;
    const char *built;
    const char *verb;        /* what the build says it does: "Making a TR-DOS disk" */
    CoreStatus (*convert)(const IDEConversionInput &in, uint8_t **out, size_t *outSize,
                          CoreError *error);
    const char *address;     /* the setting saying where the program loads, or NULL */
    uint32_t    defaultAddress;   /* when it is empty */
};

/* The most steps a profile has. */
#define IDE_TOOLCHAIN_MAX_STEPS 16
/* The most libraries (tools named by ${root:<tool>}) a build uses. */
#define IDE_TOOLCHAIN_MAX_LIBRARIES 4

struct IDEToolchain {
    const char                    *id;        /* "openwatcom": the `toolchain` setting's value */
    const char                    *name;      /* "Open Watcom C/C++" */
    const char                    *platform;  /* "msdos" */
    const IDEToolchainStep        *steps;
    int                            stepCount;
    const IDEToolchainRequirement *requirements;   /* ends with a NULL setting */
    const char                    *object;    /* a source's object: "${objectDir}/${stem}.obj" */
    const char                    *output;    /* "${build}/${name}.${dos.format}" */
    const char                    *includes;  /* its headers, ';' between: "${root}/h" */
    const char                    *symbols;   /* the program's names (debugging), or NULL */
    const char                    *symbolFormat;   /* IDESymbols reader id */
    const char                    *lines;     /* its source lines (debugging), or NULL */
    const char                    *lineFormat;
    /* "NAME=template" for every step's tool, after the tool's own; NULL-terminated, or NULL. */
    const char *const             *environment;
    /* PROGRAM: a regular expression (core/regex) of the line that makes a source the one the
     * program starts in (^\s*fn\s+main\s*\( for Z51), the project's sources of the step
     * searched for it; NULL: the project's `main` names it (an assembler's program starts at
     * its first byte, nothing in a source says which one). */
    const char                    *entry;
    const char                    *entryName;   /* what users call it: "fn main()" */
};

class IDEToolchains {
public:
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
    /* Whether a `when` holds for `config`: conditions "setting=value" separated by blanks,
     * each holding ("setting=!value": any value but that one); NULL holds always. */
    static bool holds(const char *when, const IDEResolvedConfig *config);
    /* Whether option `row` says something for a setting's `value` (a row
     * without a value takes any; a choice's or a flag's by its value). */
    static bool optionTakes(const IDEToolchainOption &row, const CoreJsonValue &value);
    /* Whether `row` adds its arguments under `config`: its setting is there, the row takes
     * its value and its `when` holds. */
    static bool applies(const IDEToolchainOption &row, const IDEResolvedConfig &config);
    /* The library (a tool) row `row`'s arguments name by ${root:<tool>}, or NULL. */
    static const IDEToolInfo *libraryOf(const IDEToolchainOption &row);
    /* Whether a row of `toolchain` names `library` (the programs it builds can use it). */
    static bool usesLibrary(const IDEToolchain &toolchain, const IDEToolInfo &library);
    /* The libraries `library` needs (a profile's requirement: its setting needs another's,
     * not none, whose rows name the other library), each once (`max`); how many. */
    static int libraryNeeds(const IDEToolInfo &library, const IDEToolInfo **out, int max);
};

#endif /* IDE_BUILD_TOOLCHAINS_H */
