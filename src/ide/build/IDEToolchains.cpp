#include "ide/build/IDEToolchains.h"

#include "core/path.h"
#include "fileformat/cpc/fmt_cpc_amsdos.h"
#include "fileformat/zx/fmt_zx_tap_disk.h"

#include <string.h>

/* ---- What the settings say to each tool ------------------------------------ */

#define END_OPTIONS { NULL, NULL, NULL, NULL }

/* The processor and the memory model, as Open Watcom's compilers and wasm
 * take them. */
#define WATCOM_CPU                                                                       \
    { "cpu", "8086", "-0", NULL }, { "cpu", "186", "-1", NULL },                         \
    { "cpu", "286", "-2", NULL }, { "cpu", "386", "-3", NULL }, { "cpu", "486", "-4", NULL }
#define WATCOM_MODEL                                                                     \
    { "dos.memoryModel", "small", "-ms", NULL }, { "dos.memoryModel", "medium", "-mm", NULL }, \
    { "dos.memoryModel", "compact", "-mc", NULL },                                       \
    { "dos.memoryModel", "large", "-ml", NULL }, { "dos.memoryModel", "huge", "-mh", NULL }
/* wcc386 and wasm in protected mode: a 386 or a 486, the flat model; the
 * arguments in registers, or on the stack when the program links a library
 * built so (Allegro's and MikMod's Watcom ports: Allegro's headers refuse
 * another convention, and the C library must be the same: clib3s). */
#define WATCOM_REGISTERS     "dos.allegro=none dos.mikmod=none"
#define WATCOM_WITH_ALLEGRO  "dos.allegro=!none"
#define WATCOM_MIKMOD_ALONE  "dos.allegro=none dos.mikmod=!none"
#define WATCOM_CPU32                                                                     \
    { "cpu", "386", "-3r", WATCOM_REGISTERS }, { "cpu", "486", "-4r", WATCOM_REGISTERS }, \
    { "cpu", "386", "-3s", WATCOM_WITH_ALLEGRO },                                        \
    { "cpu", "486", "-4s", WATCOM_WITH_ALLEGRO },                                        \
    { "cpu", "386", "-3s", WATCOM_MIKMOD_ALONE },                                        \
    { "cpu", "486", "-4s", WATCOM_MIKMOD_ALONE }
#define REAL_MODE_ONLY { "dos.mode", "real", "", NULL }
#define PROTECTED_MODE_ONLY { "dos.mode", "protected", "", NULL }
#define EITHER_MODE { "dos.mode", "real", "", NULL }, { "dos.mode", "protected", "", NULL }
#define WARNINGS_AS_ERRORS(flag)                                                         \
    { "build.warningsAsErrors", "true", flag, NULL },                                    \
    { "build.warningsAsErrors", "false", "", NULL }

/* wcc and wpp (C and C++); wcc386 and wpp386 in protected mode. Debugging
 * information is DWARF (-hd), which wlink appends to the program and the
 * debugger reads (D-048). */
#define WATCOM_COMPILER_COMMON                                                           \
    { "build.optimize", "none", "-od", NULL },                                           \
    { "build.optimize", "size", "-os", NULL },                                           \
    { "build.optimize", "speed", "-ox", NULL },                                          \
    { "build.debugInfo", "none", "", NULL },                                             \
    { "build.debugInfo", "lines", "-d1 -hd", NULL },                                     \
    { "build.debugInfo", "full", "-d2 -hd", NULL },                                      \
    { "build.defines", NULL, "-d${item}", NULL },                                        \
    { "build.includeDirs", NULL, "-i=${item}", NULL },                                   \
    { "build.warnings", "none", "-w0", NULL },                                           \
    { "build.warnings", "default", "-w1", NULL },                                        \
    { "build.warnings", "all", "-w4", NULL },                                            \
    WARNINGS_AS_ERRORS("-we")

static const IDEToolchainOption WATCOM_COMPILER32[] = {
    WATCOM_COMPILER_COMMON,
    WATCOM_CPU32,
    PROTECTED_MODE_ONLY,
    /* the libraries' headers (D-065); Allegro's want no stack checks (-s) */
    { "dos.allegro", "none", "", NULL },
    { "dos.allegro", "release", "-i=${root:allegro}/include -s", NULL },
    { "dos.allegro", "debug", "-i=${root:allegro}/include -s -dDEBUGMODE=1", NULL },
    { "dos.jgmod", "none", "", NULL },
    { "dos.jgmod", "release", "-i=${root:jgmod}/include", NULL },
    { "dos.jgmod", "debug", "-i=${root:jgmod}/include", NULL },
    { "dos.mikmod", "none", "", NULL },
    { "dos.mikmod", "release", "-i=${root:mikmod}/include", NULL },
    { "dos.mikmod", "debug", "-i=${root:mikmod}/include", NULL },
    { "tool.openwatcom.cflags", NULL, "${item}", NULL },
    END_OPTIONS,
};

static const IDEToolchainOption WATCOM_COMPILER[] = {
    WATCOM_COMPILER_COMMON,
    WATCOM_CPU,
    REAL_MODE_ONLY,
    WATCOM_MODEL,
    { "tool.openwatcom.cflags", NULL, "${item}", NULL },
    END_OPTIONS,
};

/* wasm: line numbers only; the flat model in protected mode. */
#define WATCOM_ASSEMBLER_COMMON                                                          \
    { "build.debugInfo", "none", "", NULL },                                             \
    { "build.debugInfo", "lines", "-d1", NULL },                                         \
    { "build.debugInfo", "full", "-d1", NULL },                                          \
    { "build.defines", NULL, "-d${item}", NULL },                                        \
    { "build.includeDirs", NULL, "-i=${item}", NULL },                                   \
    { "build.warnings", "none", "-w0", NULL },                                           \
    { "build.warnings", "default", "", NULL },                                           \
    { "build.warnings", "all", "-w4", NULL },                                            \
    WARNINGS_AS_ERRORS("-we")

static const IDEToolchainOption WATCOM_ASSEMBLER[] = {
    WATCOM_ASSEMBLER_COMMON,
    WATCOM_CPU,
    REAL_MODE_ONLY,
    WATCOM_MODEL,
    { "tool.openwatcom.asmflags", NULL, "${item}", NULL },
    END_OPTIONS,
};

static const IDEToolchainOption WATCOM_ASSEMBLER32[] = {
    WATCOM_ASSEMBLER_COMMON,
    WATCOM_CPU32,
    { "dos.mode", "protected", "-mf", NULL },
    { "tool.openwatcom.asmflags", NULL, "${item}", NULL },
    END_OPTIONS,
};

/* NASM, for objects (in either mode: the code chooses its processor and
 * segments itself) and for whole real-mode programs; its %include files
 * found beside the source first (NASM alone looks only where it runs and
 * in its -I directories). An object's lines
 * are Borland's debugging records (-g), which wlink turns into DWARF; a
 * whole program's are its listing (-l), its names and sections its map
 * (the [map] directive, put before the source). */
#define NASM_COMMON                                                                      \
    { "build.defines", NULL, "-D${item}", NULL },                                        \
    { "build.includeDirs", NULL, "-I${item}/", NULL },                                   \
    { "build.warnings", "none", "-w-all", NULL },                                        \
    { "build.warnings", "default", "", NULL },                                           \
    { "build.warnings", "all", "-w+all", NULL },                                         \
    WARNINGS_AS_ERRORS("-Werror"),                                                       \
    { "tool.nasm.flags", NULL, "${item}", NULL }

static const IDEToolchainOption NASM_OBJECT[] = {
    NASM_COMMON,
    EITHER_MODE,
    { "build.debugInfo", "none", "", NULL },
    { "build.debugInfo", "lines", "-g", NULL },
    { "build.debugInfo", "full", "-g", NULL },
    END_OPTIONS,
};

static const IDEToolchainOption NASM[] = {
    NASM_COMMON,
    REAL_MODE_ONLY,
    { "build.debugInfo", "none", "", NULL },
    { "build.debugInfo", "lines", "-l ${lines} --before \"[map all ${symbols}]\"", NULL },
    { "build.debugInfo", "full", "-l ${lines} --before \"[map all ${symbols}]\"", NULL },
    END_OPTIONS,
};

/* wlink: the format, the debugging information, the libraries. */
static const IDEToolchainOption WATCOM_LINKER[] = {
    { "dos.format", "exe", "system dos", NULL },
    { "dos.format", "com", "system com", NULL },
    { "build.debugInfo", "none", "", NULL },
    { "build.debugInfo", "lines", "debug dwarf lines", NULL },
    { "build.debugInfo", "full", "debug dwarf all", NULL },
    { "build.libraryDirs", NULL, "libpath ${item}", NULL },
    { "build.libraries", NULL, "library ${item}", NULL },
    REAL_MODE_ONLY,
    { "tool.openwatcom.ldflags", NULL, "${item}", NULL },
    END_OPTIONS,
};

/* wlink in protected mode: the extender's system (PMODE/W is bound into
 * the program; DOS/4GW is a program of its own, the runtime below). */
static const IDEToolchainOption WATCOM_LINKER32[] = {
    { "dos.extender", "dos4gw", "system dos4g", NULL },
    { "dos.extender", "pmodew", "system pmodew", NULL },
    { "build.debugInfo", "none", "", NULL },
    { "build.debugInfo", "lines", "debug dwarf lines", NULL },
    { "build.debugInfo", "full", "debug dwarf all", NULL },
    { "build.libraryDirs", NULL, "libpath ${item}", NULL },
    { "build.libraries", NULL, "library ${item}", NULL },
    /* the libraries (D-065): their Open Watcom builds, beside DJGPP's in lib/ */
    { "dos.allegro", "none", "", NULL },
    { "dos.allegro", "release", "libpath ${root:allegro}/lib library alleg", NULL },
    { "dos.allegro", "debug", "libpath ${root:allegro}/lib library alld", NULL },
    { "dos.jgmod", "none", "", NULL },
    { "dos.jgmod", "release", "libpath ${root:jgmod}/lib library jgmod", NULL },
    { "dos.jgmod", "debug", "libpath ${root:jgmod}/lib library jgmodd", NULL },
    { "dos.mikmod", "none", "", NULL },
    { "dos.mikmod", "release", "libpath ${root:mikmod}/lib library mikmod", NULL },
    { "dos.mikmod", "debug", "libpath ${root:mikmod}/lib library mikmodd", NULL },
    PROTECTED_MODE_ONLY,
    { "tool.openwatcom.ldflags", NULL, "${item}", NULL },
    END_OPTIONS,
};

static const IDEToolchainOption WATCOM_RUNTIME[] = {
    { "dos.extender", "dos4gw", "${root}/binw/dos4gw.exe", NULL },
    END_OPTIONS,
};

/* DJGPP's GCC: 32-bit code for a 386 or a 486 (no row for older ones:
 * DJGPP cannot build for them); DWARF in the program (-g), which the
 * debugger reads. */
#define DJGPP_COMMON                                                                     \
    { "build.debugInfo", "none", "", NULL },                                             \
    { "build.debugInfo", "lines", "-g1", NULL },                                         \
    { "build.debugInfo", "full", "-g", NULL },                                           \
    { "cpu", "386", "-march=i386", NULL }, { "cpu", "486", "-march=i486", NULL }

static const IDEToolchainOption DJGPP_COMPILER[] = {
    DJGPP_COMMON,
    /* Allegro 4.2's headers define their inline functions as GNU C89 did (extern inline:
     * no copy in each object; the library has the one) */
    { "dos.allegro", "none", "", NULL },
    { "dos.allegro", "release", "-I${root:allegro}/include -fgnu89-inline", NULL },
    { "dos.allegro", "debug", "-I${root:allegro}/include -fgnu89-inline -DDEBUGMODE=1", NULL },
    { "dos.jgmod", "none", "", NULL },
    { "dos.jgmod", "release", "-I${root:jgmod}/include", NULL },
    { "dos.jgmod", "debug", "-I${root:jgmod}/include", NULL },
    { "dos.mikmod", "none", "", NULL },
    { "dos.mikmod", "release", "-I${root:mikmod}/include", NULL },
    { "dos.mikmod", "debug", "-I${root:mikmod}/include", NULL },
    { "build.optimize", "none", "-O0", NULL },
    { "build.optimize", "size", "-Os", NULL },
    { "build.optimize", "speed", "-O2", NULL },
    { "build.defines", NULL, "-D${item}", NULL },
    { "build.includeDirs", NULL, "-I${item}", NULL },
    { "build.warnings", "none", "-w", NULL },
    { "build.warnings", "default", "", NULL },
    { "build.warnings", "all", "-Wall -Wextra", NULL },
    WARNINGS_AS_ERRORS("-Werror"),
    { "tool.djgpp.cflags", NULL, "${item}", NULL },
    END_OPTIONS,
};

/* NASM's objects for DJGPP: COFF, as its linker takes them (no lines in them). */
static const IDEToolchainOption NASM_COFF[] = {
    NASM_COMMON,
    END_OPTIONS,
};

/* g++ links (the C++ library only when an object needs it). */
static const IDEToolchainOption DJGPP_LINKER[] = {
    DJGPP_COMMON,
    { "build.libraryDirs", NULL, "-L${item}", NULL },
    { "tool.djgpp.ldflags", NULL, "${item}", NULL },
    END_OPTIONS,
};

/* After the objects: what they need from libraries (GNU ld takes from an archive only what
 * the objects before it need), each before those it uses: the project's own, then JGMOD and
 * MikMod, then Allegro (JGMOD plays through it). */
static const IDEToolchainOption DJGPP_LIBRARIES[] = {
    { "build.libraries", NULL, "-l${item}", NULL },
    { "dos.jgmod", "none", "", NULL },
    { "dos.jgmod", "release", "-L${root:jgmod}/lib -ljgmod", NULL },
    { "dos.jgmod", "debug", "-L${root:jgmod}/lib -ljgmodd", NULL },
    { "dos.mikmod", "none", "", NULL },
    { "dos.mikmod", "release", "-L${root:mikmod}/lib -lmikmod", NULL },
    { "dos.mikmod", "debug", "-L${root:mikmod}/lib -lmikmodd", NULL },
    { "dos.allegro", "none", "", NULL },
    { "dos.allegro", "release", "-L${root:allegro}/lib -lalleg", NULL },
    { "dos.allegro", "debug", "-L${root:allegro}/lib -lalld", NULL },
    END_OPTIONS,
};

/* ---- The profiles ------------------------------------------------------------ */

#define WHEN_REAL "dos.mode=real"
#define WHEN_PROTECTED "dos.mode=protected"

#define WATCOM_COMPILE(patterns, program, options, when)                                 \
    { IDE_STEP_COMPILE, patterns, NULL, "openwatcom",                                    \
      "${bin}/" program "${exe} -q -bt=dos -fr -ad=${depfile} -fo=${object}",            \
      options, "${source}", IDE_DEPENDENCIES_MAKE, "watcom", "Compiling", when, NULL, NULL, \
      NULL, NULL }
#define WATCOM_ASSEMBLE(options, when)                                                   \
    { IDE_STEP_COMPILE, "*.asm", "wasm", "openwatcom",                                   \
      "${bin}/wasm${exe} -q -bt=dos -fr -fo=${object}", options, "${source}",            \
      IDE_DEPENDENCIES_MASM_INCLUDES, "watcom", "Assembling", when, NULL, NULL, NULL,    \
      NULL }
#define WATCOM_LINK(options, when, runtime)                                              \
    { IDE_STEP_LINK, NULL, NULL, "openwatcom",                                           \
      "${bin}/wlink${exe} option quiet name ${output} option map=${symbols}", options,   \
      "file ${object}", IDE_DEPENDENCIES_NONE, "watcom", "Linking", when, runtime, NULL, \
      NULL, NULL }

static const IDEToolchainStep WATCOM_STEPS[] = {
    WATCOM_COMPILE("*.c", "wcc", WATCOM_COMPILER, WHEN_REAL),
    WATCOM_COMPILE("*.cpp;*.cxx;*.cc", "wpp", WATCOM_COMPILER, WHEN_REAL),
    WATCOM_COMPILE("*.c", "wcc386", WATCOM_COMPILER32, WHEN_PROTECTED),
    WATCOM_COMPILE("*.cpp;*.cxx;*.cc", "wpp386", WATCOM_COMPILER32, WHEN_PROTECTED),
    WATCOM_ASSEMBLE(WATCOM_ASSEMBLER, WHEN_REAL),
    WATCOM_ASSEMBLE(WATCOM_ASSEMBLER32, WHEN_PROTECTED),
    { IDE_STEP_COMPILE, "*.asm", "nasm", "nasm",
      "${bin}/nasm${exe} -f obj -MD ${depfile} -I${sourceDir}/ -o ${object}", NASM_OBJECT,
      "${source}",
      IDE_DEPENDENCIES_MAKE, "nasm", "Assembling", NULL, NULL, NULL, NULL, NULL },
    WATCOM_LINK(WATCOM_LINKER, WHEN_REAL, NULL),
    WATCOM_LINK(WATCOM_LINKER32, WHEN_PROTECTED, WATCOM_RUNTIME),
};

/* The libraries (D-065): built for DJGPP and for Open Watcom's protected mode (32-bit code);
 * JGMOD plays through Allegro's sound. */
#define LIBRARY_NEEDS(setting, needs, needsValue, why)                                   \
    { setting, "release", needs, needsValue, why }, { setting, "debug", needs, needsValue, why }
#define LIBRARIES_NEED_PROTECTED_MODE                                                    \
    LIBRARY_NEEDS("dos.allegro", "dos.mode", "protected",                                \
                  "Allegro is built for 32-bit programs: choose protected mode"),        \
    LIBRARY_NEEDS("dos.jgmod", "dos.mode", "protected",                                  \
                  "JGMOD is built for 32-bit programs: choose protected mode"),          \
    LIBRARY_NEEDS("dos.mikmod", "dos.mode", "protected",                                 \
                  "MikMod is built for 32-bit programs: choose protected mode")
#define JGMOD_NEEDS_ALLEGRO                                                              \
    LIBRARY_NEEDS("dos.jgmod", "dos.allegro", "!none", "JGMOD needs Allegro: choose Allegro too")

static const IDEToolchainRequirement WATCOM_REQUIREMENTS[] = {
    LIBRARIES_NEED_PROTECTED_MODE,
    JGMOD_NEEDS_ALLEGRO,
    { "dos.format", "com", "dos.memoryModel", "small",
      "a .COM program needs the small memory model" },
    { "dos.mode", "protected", "dos.format", "exe",
      "a protected-mode program is an .EXE" },
    { NULL, NULL, NULL, NULL, NULL },
};

#define DJGPP_COMPILE(patterns, program, verb)                                           \
    { IDE_STEP_COMPILE, patterns, NULL, "djgpp",                                         \
      "${bin}/i586-pc-msdosdjgpp-" program "${exe} -c -MMD -MF ${depfile} -o ${object}", \
      DJGPP_COMPILER, "${source}", IDE_DEPENDENCIES_MAKE, "gcc", verb, NULL, NULL, NULL, \
      NULL, NULL }

static const IDEToolchainStep DJGPP_STEPS[] = {
    DJGPP_COMPILE("*.c", "gcc", "Compiling"),
    DJGPP_COMPILE("*.cpp;*.cxx;*.cc", "g++", "Compiling"),
    DJGPP_COMPILE("*.s;*.S", "gcc", "Assembling"),
    { IDE_STEP_COMPILE, "*.asm", NULL, "nasm",
      "${bin}/nasm${exe} -f coff -MD ${depfile} -I${sourceDir}/ -o ${object}", NASM_COFF,
      "${source}", IDE_DEPENDENCIES_MAKE, "nasm", "Assembling", NULL, NULL, NULL, NULL, NULL },
    { IDE_STEP_LINK, NULL, NULL, "djgpp", "${bin}/i586-pc-msdosdjgpp-g++${exe} -o ${output}",
      DJGPP_LINKER, "${object}", IDE_DEPENDENCIES_NONE, "gcc", "Linking", NULL, NULL,
      DJGPP_LIBRARIES, NULL, NULL },
};

static const IDEToolchainStep NASM_STEPS[] = {
    { IDE_STEP_PROGRAM, "*.asm", NULL, "nasm",
      "${bin}/nasm${exe} -f bin -MD ${depfile} -I${sourceDir}/ -o ${output}", NASM, "${source}",
      IDE_DEPENDENCIES_MAKE, "nasm", "Assembling", NULL, NULL, NULL, NULL, NULL },
};

/* Z51 with z51c (14 §F step 5): the whole program from its main file and what it imports; the
 * debugger's names, lines and variables in its JSON (z51c --debug) */
#define Z51_COMMON                                                                       \
    { "build.optimize", "none", "-O balanced", NULL },                                   \
    { "build.optimize", "speed", "-O speed", NULL },                                     \
    { "build.optimize", "size", "-O size", NULL },                                       \
    { "build.debugInfo", "none", "", NULL },                                             \
    { "build.debugInfo", "lines", "--debug ${symbols}", NULL },                          \
    { "build.debugInfo", "full", "--debug ${symbols}", NULL },                           \
    { "build.defines", NULL, "-D ${item}", NULL },                                       \
    { "build.includeDirs", NULL, "-I ${item}", NULL },                                   \
    { "tool.z51.flags", NULL, "${item}", NULL }

static const IDEToolchainOption Z51[] = {
    Z51_COMMON,
    { "zx.machine", "48k", "--machine zx48", NULL },
    { "zx.machine", "128k", "--machine zx128", NULL },
    { "zx.machine", "plus2a", "--machine zx128", NULL },     /* its memory is the 128K's */
    { "zx.machine", "plus3", "--machine zx128", NULL },
    { "zx.machine", "pentagon", "--machine zx128", NULL },
    { "zx.machine", "inves", "--machine zx48", NULL },       /* the 48K's */
    { "zx.output", "sna", "", NULL },
    { "zx.output", "tap", "", NULL },
    { "zx.output", "trd", "", NULL },                        /* a .tap, the IDE's disk of it */
    { "zx.output", "dsk", "", NULL },
    { "zx.org", NULL, "--org ${item}", NULL },
    END_OPTIONS,
};

/* The CPC's (D-085): its model, the mode the library is compiled for, its file (z51c makes the
 * .cdt, .dsk and .sna itself) */
static const IDEToolchainOption Z51_CPC[] = {
    Z51_COMMON,
    { "cpc.machine", "464", "--machine cpc464", NULL },
    { "cpc.machine", "6128", "--machine cpc6128", NULL },
    { "cpc.mode", "0", "-D CPC_MODE=0", NULL },
    { "cpc.mode", "1", "-D CPC_MODE=1", NULL },
    { "cpc.mode", "2", "-D CPC_MODE=2", NULL },
    { "cpc.output", "cdt", "", NULL },
    { "cpc.output", "dsk", "", NULL },
    { "cpc.output", "sna", "", NULL },
    { "cpc.org", NULL, "--org ${item}", NULL },
    END_OPTIONS,
};

#define Z51_STEP(options)                                                                \
    { IDE_STEP_PROGRAM, "*.z51", NULL, "z51", "${bin}/z51c${exe} --deps ${depfile} -o ${output}", \
      options, "${source}", IDE_DEPENDENCIES_MAKE, "gcc", "Compiling", NULL, NULL, NULL, NULL, \
      NULL }

static const IDEToolchainStep Z51_STEPS[] = {
    Z51_STEP(Z51),
};

static const IDEToolchainStep Z51_CPC_STEPS[] = {
    Z51_STEP(Z51_CPC),
};

/* SjASMPlus (D-064): the whole program from its main file and what it INCLUDEs. The source
 * saves the program itself (SAVESNA, SAVETAP): the IDE says where and what in defines it
 * reads, RIDE51_OUTPUT (the file, in quotes), RIDE51_SNA, RIDE51_TAP, RIDE51_TRD or RIDE51_DSK
 * (zx.output; a disk, RIDE51_DISK with either: the source saves its code alone as a tape of
 * CODE, the IDE makes the disk), RIDE51_ZX48 or RIDE51_ZX128 (zx.machine, for its DEVICE) and
 * RIDE51_ORG (zx.org, when given); the new project's main.asm does so. Its names and lines
 * are in its SLD file (--sld). It has no warnings as errors. */
#define SJASMPLUS_COMMON                                                                 \
    { "build.debugInfo", "none", "", NULL },                                             \
    { "build.debugInfo", "lines", "--sld=${symbols}", NULL },                            \
    { "build.debugInfo", "full", "--sld=${symbols}", NULL },                             \
    { "build.defines", NULL, "-D${item}", NULL },                                        \
    { "build.includeDirs", NULL, "-I ${item}", NULL },                                   \
    { "build.warnings", "none", "-Wno-all", NULL },                                      \
    { "build.warnings", "default", "", NULL },                                           \
    { "build.warnings", "all", "-Wall", NULL },                                          \
    { "build.warningsAsErrors", "false", "", NULL },                                     \
    { "tool.sjasmplus.flags", NULL, "${item}", NULL }

static const IDEToolchainOption SJASMPLUS[] = {
    SJASMPLUS_COMMON,
    { "zx.machine", "48k", "-DRIDE51_ZX48", NULL },
    { "zx.machine", "128k", "-DRIDE51_ZX128", NULL },
    { "zx.machine", "plus2a", "-DRIDE51_ZX128", NULL },
    { "zx.machine", "plus3", "-DRIDE51_ZX128", NULL },
    { "zx.machine", "pentagon", "-DRIDE51_ZX128", NULL },
    { "zx.machine", "inves", "-DRIDE51_ZX48", NULL },
    { "zx.output", "sna", "-DRIDE51_SNA", NULL },
    { "zx.output", "tap", "-DRIDE51_TAP", NULL },
    { "zx.output", "trd", "-DRIDE51_TRD -DRIDE51_DISK", NULL },   /* the code alone: the */
    { "zx.output", "dsk", "-DRIDE51_DSK -DRIDE51_DISK", NULL },   /* IDE's disk of it */
    { "zx.org", NULL, "-DRIDE51_ORG=${item}", NULL },
    END_OPTIONS,
};

/* The CPC's: RIDE51_CPC464 or RIDE51_CPC6128 (cpc.machine, for its DEVICE), RIDE51_CDT or
 * RIDE51_SNA (cpc.output: SAVECDT, SAVECPCSNA), RIDE51_ORG (cpc.org). */
static const IDEToolchainOption SJASMPLUS_CPC[] = {
    SJASMPLUS_COMMON,
    { "cpc.machine", "464", "-DRIDE51_CPC464", NULL },
    { "cpc.machine", "6128", "-DRIDE51_CPC6128", NULL },
    { "cpc.output", "cdt", "-DRIDE51_CDT", NULL },
    { "cpc.output", "sna", "-DRIDE51_SNA", NULL },
    { "cpc.org", NULL, "-DRIDE51_ORG=${item}", NULL },
    END_OPTIONS,
};

#define SJASMPLUS_STEP(options)                                                           \
    { IDE_STEP_PROGRAM, "*.asm;*.a80", NULL, "sjasmplus",                                \
      "${bin}/sjasmplus${exe} --nologo --fullpath=on --msg=war --cleanonerror "          \
      "-DRIDE51_OUTPUT=\"${output}\"",                                                   \
      options, "${source}", IDE_DEPENDENCIES_SJASMPLUS_INCLUDES, "sjasmplus", "Assembling", \
      NULL, NULL, NULL, NULL, NULL }

static const IDEToolchainStep SJASMPLUS_STEPS[] = {
    SJASMPLUS_STEP(SJASMPLUS),
};

static const IDEToolchainStep SJASMPLUS_CPC_STEPS[] = {
    SJASMPLUS_STEP(SJASMPLUS_CPC),
};

static const IDEToolchainRequirement DJGPP_REQUIREMENTS[] = {
    JGMOD_NEEDS_ALLEGRO,
    { NULL, NULL, NULL, NULL, NULL },
};

/* z88dk (D-066): zcc compiles each C source (sccz80 or zsdcc, `tool.z88dk.compiler`, with the
 * classic or the new library, `tool.z88dk.library`) and assembles each assembler source
 * (z80asm's syntax) into an object, then links them with the library and makes the Spectrum
 * program (appmake: a .tap with its BASIC loader, or a .sna). With debugging information
 * (-debug) the map holds every C and assembler line's address and SDCC's CDB records of the
 * types and variables; sccz80 then keeps a chain of frames in __debug_framepointer. The
 * compiler and the library must be the same for every step: each has its own rows. */
#define Z88DK_DEBUG                                                                      \
    { "build.debugInfo", "none", "", NULL },                                             \
    { "build.debugInfo", "lines", "-debug", NULL },                                      \
    { "build.debugInfo", "full", "-debug", NULL }
#define Z88DK_COMPILE_COMMON                                                             \
    Z88DK_DEBUG,                                                                         \
    { "build.defines", NULL, "-D${item}", NULL },                                        \
    { "build.includeDirs", NULL, "-I${item}", NULL },                                    \
    { "tool.z88dk.cflags", NULL, "${item}", NULL }
/* sccz80 warns of the classes it has on by default; none takes each away (it has no
 * warnings as errors); copt's peephole levels. */
#define SCCZ80_ROWS                                                                      \
    { "tool.z88dk.library", "classic", "", NULL },                                       \
    { "tool.z88dk.library", "new", "-clib=new", NULL }
#define SDCC_ROWS                                                                        \
    { "tool.z88dk.library", "classic", "", NULL },                                       \
    { "tool.z88dk.library", "new", "-clib=sdcc_iy", NULL }

static const IDEToolchainOption Z88DK_SCCZ80[] = {
    SCCZ80_ROWS,
    Z88DK_COMPILE_COMMON,
    { "build.optimize", "none", "-O0", NULL },
    { "build.optimize", "size", "-O2", NULL },
    { "build.optimize", "speed", "-O3 --opt-code-speed", NULL },
    { "build.warnings", "none",
      "-Cc-Wno-incompatible-function-types -Cc-Wno-incompatible-pointer-types "
      "-Cc-Wno-conversion -Cc-Wno-void -Cc-Wno-unreachable -Cc-Wno-parser "
      "-Cc-Wno-overlong-initialization -Cc-Wno-incorrect-function-declspec "
      "-Cc-Wno-invalid-value -Cc-Wno-invalid-function-definition -Cc-Wno-limited-range "
      "-Cc-Wno-implicit-function-definition -Cc-Wno-unsupported-feature "
      "-Cc-Wno-division-by-zero", NULL },
    { "build.warnings", "default", "", NULL },
    { "build.warnings", "all", "-Cc-Wall", NULL },
    { "build.warningsAsErrors", "false", "", NULL },
    END_OPTIONS,
};

/* zsdcc warns of everything it can by default (it cannot be quieted as a whole); its
 * peephole levels, and SDCC's own leaning to size or speed. */
static const IDEToolchainOption Z88DK_SDCC[] = {
    SDCC_ROWS,
    Z88DK_COMPILE_COMMON,
    { "build.optimize", "none", "-SO0", NULL },
    { "build.optimize", "size", "-SO3 --opt-code-size", NULL },
    { "build.optimize", "speed", "-SO3 --opt-code-speed", NULL },
    { "build.warnings", "default", "", NULL },
    { "build.warnings", "all", "", NULL },
    WARNINGS_AS_ERRORS("-Cs--Werror"),
    END_OPTIONS,
};

/* z80asm alone for assembler sources, with what zcc gives it (the target's and the library's
 * include directories, the compiler's define): zcc's own run keeps no listing, and -debug's
 * map marks only the lines with labels. It runs in the source's directory, given the file's
 * name, so -O puts the object and its listing (-l: every instruction's line, the debugger's)
 * in the object's directory. It has no warnings to choose. */
#define Z88DK_ASSEMBLER_COMMON                                                           \
    Z88DK_DEBUG,                                                                         \
    { "build.defines", NULL, "-D${item}", NULL },                                        \
    { "build.includeDirs", NULL, "-I${item}", NULL },                                    \
    { "tool.z88dk.asmflags", NULL, "${item}", NULL }

static const IDEToolchainOption Z88DK_ASSEMBLER_SCCZ80[] = {
    Z88DK_ASSEMBLER_COMMON,
    { "tool.z88dk.library", "classic", "", NULL },
    { "tool.z88dk.library", "new", "-I${root}/libsrc/newlib/target/zx", NULL },
    END_OPTIONS,
};

static const IDEToolchainOption Z88DK_ASSEMBLER_SDCC[] = {
    Z88DK_ASSEMBLER_COMMON,
    { "tool.z88dk.library", "classic", "", NULL },
    { "tool.z88dk.library", "new", "-I${root}/libsrc/newlib/target/zx -D__SDCC_IX", NULL },
    END_OPTIONS,
};

/* The CPC's: the classic library only (the new one has no CPC target: a requirement). */
static const IDEToolchainOption Z88DK_ASSEMBLER_CPC[] = {
    Z88DK_ASSEMBLER_COMMON,
    { "tool.z88dk.library", "classic", "", NULL },
    END_OPTIONS,
};

/* The link: the library, the program's kind, model and start. */
#define Z88DK_LINK_BASE                                                                  \
    Z88DK_DEBUG,                                                                         \
    { "build.libraryDirs", NULL, "-L${item}", NULL },                                    \
    { "tool.z88dk.ldflags", NULL, "${item}", NULL }
#define Z88DK_LINK_COMMON                                                                \
    Z88DK_LINK_BASE,                                                                     \
    { "zx.output", "sna", "-subtype=sna", NULL },                                        \
    { "zx.output", "tap", "", NULL },                                                    \
    { "zx.output", "trd", "", NULL },                                                    \
    { "zx.output", "dsk", "", NULL },                                                    \
    { "zx.machine", "48k", "", NULL },                                                   \
    { "zx.machine", "128k", "-Cz--128", NULL },                                          \
    { "zx.machine", "plus2a", "-Cz--128", NULL },                                        \
    { "zx.machine", "plus3", "-Cz--128", NULL },                                         \
    { "zx.machine", "pentagon", "-Cz--128", NULL },                                      \
    { "zx.machine", "inves", "", NULL },                                                 \
    { "zx.org", NULL, "-zorg=${item}", NULL }

static const IDEToolchainOption Z88DK_LINK_SCCZ80[] = {
    SCCZ80_ROWS,
    Z88DK_LINK_COMMON,
    END_OPTIONS,
};

static const IDEToolchainOption Z88DK_LINK_SDCC[] = {
    SDCC_ROWS,
    Z88DK_LINK_COMMON,
    END_OPTIONS,
};

/* The CPC's program: a binary the IDE puts on an AMSDOS disk (CONVERSIONS); the classic
 * library. */
static const IDEToolchainOption Z88DK_LINK_CPC_SCCZ80[] = {
    { "tool.z88dk.library", "classic", "", NULL },
    Z88DK_LINK_BASE,
    { "cpc.output", "dsk", "", NULL },
    { "cpc.org", NULL, "-zorg=${item}", NULL },
    END_OPTIONS,
};

static const IDEToolchainOption Z88DK_LINK_CPC_SDCC[] = {
    { "tool.z88dk.library", "classic", "", NULL },
    Z88DK_LINK_BASE,
    { "cpc.output", "dsk", "", NULL },
    { "cpc.org", NULL, "-zorg=${item}", NULL },
    END_OPTIONS,
};

static const IDEToolchainOption Z88DK_LIBRARIES[] = {
    { "build.libraries", NULL, "-l${item}", NULL },
    END_OPTIONS,
};

#define WHEN_SCCZ80 "tool.z88dk.compiler=sccz80"
#define WHEN_SDCC "tool.z88dk.compiler=sdcc"
/* zcc for a target ("zx", "cpc"); z80asm with its definitions. */
#define Z88DK_ZCC(target) "${bin}/zcc${exe} +" target " -vn"
#define Z88DK_ASSEMBLE(target, define, options, when)                                    \
    { IDE_STEP_COMPILE, "*.asm", NULL, "z88dk",                                          \
      "${bin}/z88dk-z80asm${exe} -mz80 -l -I${root}/lib/target/" target "/def "          \
      "-I${root}/lib " define " -I${sourceDir} -O${objectDir}", options, "${sourceName}", \
      IDE_DEPENDENCIES_Z80ASM_INCLUDES, "z88dk", "Assembling", when, NULL, NULL,         \
      "${sourceDir}", "${objectDir}/${stem}.lis" }

/* A target's steps: each C source compiled, each assembler source assembled (with the
 * compiler's define), the program linked (`app`: made by appmake too). */
#define Z88DK_STEPS_OF(target, app, asm_sccz80, asm_sdcc, link_sccz80, link_sdcc)        \
    { IDE_STEP_COMPILE, "*.c", NULL, "z88dk", Z88DK_ZCC(target) " -c -MD -o ${object}",  \
      Z88DK_SCCZ80, "${source}", IDE_DEPENDENCIES_MAKE, "z88dk", "Compiling", WHEN_SCCZ80, \
      NULL, NULL, NULL, NULL },                                                          \
    { IDE_STEP_COMPILE, "*.c", NULL, "z88dk",                                            \
      Z88DK_ZCC(target) " -compiler=sdcc -c -MD -o ${object}", Z88DK_SDCC, "${source}",  \
      IDE_DEPENDENCIES_MAKE, "z88dk", "Compiling", WHEN_SDCC, NULL, NULL, NULL, NULL },  \
    Z88DK_ASSEMBLE(target, "-D__SCCZ80", asm_sccz80, WHEN_SCCZ80),                       \
    Z88DK_ASSEMBLE(target, "-D__SDCC", asm_sdcc, WHEN_SDCC),                             \
    { IDE_STEP_LINK, NULL, NULL, "z88dk",                                                \
      Z88DK_ZCC(target) " -m" app " -o ${build}/${name}.bin", link_sccz80,               \
      "${object}", IDE_DEPENDENCIES_NONE, "z88dk", "Linking", WHEN_SCCZ80, NULL,         \
      Z88DK_LIBRARIES, NULL, NULL },                                                     \
    { IDE_STEP_LINK, NULL, NULL, "z88dk",                                                \
      Z88DK_ZCC(target) " -compiler=sdcc -m" app " -o ${build}/${name}.bin",             \
      link_sdcc, "${object}", IDE_DEPENDENCIES_NONE, "z88dk", "Linking", WHEN_SDCC, NULL, \
      Z88DK_LIBRARIES, NULL, NULL }

static const IDEToolchainStep Z88DK_STEPS[] = {
    Z88DK_STEPS_OF("zx", " -create-app", Z88DK_ASSEMBLER_SCCZ80, Z88DK_ASSEMBLER_SDCC,
                   Z88DK_LINK_SCCZ80, Z88DK_LINK_SDCC),
};

static const IDEToolchainStep Z88DK_CPC_STEPS[] = {
    Z88DK_STEPS_OF("cpc", "", Z88DK_ASSEMBLER_CPC, Z88DK_ASSEMBLER_CPC, Z88DK_LINK_CPC_SCCZ80,
                   Z88DK_LINK_CPC_SDCC),
};

/* zcc's temporary files in the objects' directory, never the system's (D-029). */
static const char *const Z88DK_ENVIRONMENT[] = { "TMPDIR=${objects}", NULL };

static const IDEToolchainRequirement NO_REQUIREMENTS[] = {
    { NULL, NULL, NULL, NULL, NULL },
};

/* A TR-DOS disk needs TR-DOS: the Pentagon's Beta 128 (D-060); a +3DOS disk the +3 (D-080). */
static const IDEToolchainRequirement SPECTRUM_REQUIREMENTS[] = {
    { "zx.output", "trd", "zx.machine", "pentagon",
      "a TR-DOS disk runs on the Pentagon (its Beta 128 disk interface): choose the Pentagon" },
    { "zx.output", "dsk", "zx.machine", "plus3",
      "a +3DOS disk runs on the +3 (its disk drive): choose the +3" },
    { NULL, NULL, NULL, NULL, NULL },
};

/* What each CPC toolchain makes: SjASMPlus tapes and snapshots, z88dk disks (appmake), with
 * the classic library (the new one has no CPC target). */
static const IDEToolchainRequirement SJASMPLUS_CPC_REQUIREMENTS[] = {
    { "cpc.output", "dsk", "cpc.output", "cdt",
      "SjASMPlus makes CPC tapes and snapshots: choose the tape or the snapshot" },
    { NULL, NULL, NULL, NULL, NULL },
};

static const IDEToolchainRequirement Z88DK_CPC_REQUIREMENTS[] = {
    { "cpc.output", "cdt", "cpc.output", "dsk", "z88dk makes CPC disks: choose the disk" },
    { "cpc.output", "sna", "cpc.output", "dsk", "z88dk makes CPC disks: choose the disk" },
    { "tool.z88dk.library", "new", "tool.z88dk.library", "classic",
      "z88dk's new library has no CPC target: choose the classic library" },
    { NULL, NULL, NULL, NULL, NULL },
};

/* The libraries are C's: NASM alone links none ("toolchain" is never "c" here). */
static const IDEToolchainRequirement NASM_REQUIREMENTS[] = {
    LIBRARY_NEEDS("dos.allegro", "toolchain", "c",
                  "Allegro is a library for C programs: choose DJGPP or Open Watcom"),
    LIBRARY_NEEDS("dos.jgmod", "toolchain", "c",
                  "JGMOD is a library for C programs: choose DJGPP or Open Watcom"),
    LIBRARY_NEEDS("dos.mikmod", "toolchain", "c",
                  "MikMod is a library for C programs: choose DJGPP or Open Watcom"),
    { NULL, NULL, NULL, NULL, NULL },
};

static const IDEToolchain TOOLCHAINS[] = {
    { "openwatcom", "Open Watcom C/C++", "msdos", WATCOM_STEPS,
      (int)CORE_ARRAY_COUNT(WATCOM_STEPS), WATCOM_REQUIREMENTS, "${objectDir}/${stem}.obj",
      "${build}/${name}.${dos.format}", "${root}/h", "${objects}/${name}.map", "watcom-map",
      "${output}", "watcom-dwarf", NULL, NULL, NULL },
    { "nasm", "NASM alone", "msdos", NASM_STEPS, (int)CORE_ARRAY_COUNT(NASM_STEPS),
      NASM_REQUIREMENTS, NULL, "${build}/${name}.${dos.format}", NULL, "${build}/${name}.map",
      "nasm-map", "${build}/${name}.lst", "nasm-listing", NULL, NULL, NULL },
    { "djgpp", "DJGPP (GCC)", "msdos", DJGPP_STEPS, (int)CORE_ARRAY_COUNT(DJGPP_STEPS),
      DJGPP_REQUIREMENTS, "${objectDir}/${stem}.o", "${build}/${name}.exe",
      "${root}/i586-pc-msdosdjgpp/sys-include;${root}/lib/gcc/i586-pc-msdosdjgpp/12.2.0/include",
      "${output}", "coff-symbols", "${output}", "djgpp-dwarf", NULL, NULL, NULL },
    { "z51", "Z51", "zxspectrum", Z51_STEPS, (int)CORE_ARRAY_COUNT(Z51_STEPS),
      SPECTRUM_REQUIREMENTS, NULL, "${build}/${name}.${zx.output}",
      "${root}/data/z51/lib/zx;${root}/data/z51/lib/common",
      "${build}/${name}.json", "z51-debug", NULL, NULL, NULL, "^\\s*fn\\s+main\\s*\\(",
      "fn main()" },
    { "sjasmplus", "SjASMPlus", "zxspectrum", SJASMPLUS_STEPS,
      (int)CORE_ARRAY_COUNT(SJASMPLUS_STEPS), SPECTRUM_REQUIREMENTS, NULL,
      "${build}/${name}.${zx.output}", NULL, "${build}/${name}.sld", "sjasmplus-sld", NULL,
      NULL, NULL, NULL, NULL },
    { "z88dk", "z88dk", "zxspectrum", Z88DK_STEPS, (int)CORE_ARRAY_COUNT(Z88DK_STEPS),
      SPECTRUM_REQUIREMENTS, "${objectDir}/${stem}.o", "${build}/${name}.${zx.output}",
      "${root}/include", "${build}/${name}.map", "z88dk-map", NULL, "z80asm-listing",
      Z88DK_ENVIRONMENT, NULL, NULL },
    { "z51", "Z51", "amstradcpc", Z51_CPC_STEPS, (int)CORE_ARRAY_COUNT(Z51_CPC_STEPS),
      NO_REQUIREMENTS, NULL, "${build}/${name}.${cpc.output}",
      "${root}/data/z51/lib/cpc;${root}/data/z51/lib/common", "${build}/${name}.json",
      "z51-debug", NULL, NULL, NULL, "^\\s*fn\\s+main\\s*\\(", "fn main()" },
    { "sjasmplus", "SjASMPlus", "amstradcpc", SJASMPLUS_CPC_STEPS,
      (int)CORE_ARRAY_COUNT(SJASMPLUS_CPC_STEPS), SJASMPLUS_CPC_REQUIREMENTS, NULL,
      "${build}/${name}.${cpc.output}", NULL, "${build}/${name}.sld", "sjasmplus-sld", NULL,
      NULL, NULL, NULL, NULL },
    { "z88dk", "z88dk", "amstradcpc", Z88DK_CPC_STEPS, (int)CORE_ARRAY_COUNT(Z88DK_CPC_STEPS),
      Z88DK_CPC_REQUIREMENTS, "${objectDir}/${stem}.o", "${build}/${name}.${cpc.output}",
      "${root}/include", "${build}/${name}.map", "z88dk-map", NULL, "z80asm-listing",
      Z88DK_ENVIRONMENT, NULL, NULL },
};

static CoreStatus tapToTrd(const IDEConversionInput &in, uint8_t **out, size_t *size,
                           CoreError *error)
{
    return fmt_zx_tap_to_trd(in.data, in.size, out, size, error);
}

static CoreStatus tapToDsk(const IDEConversionInput &in, uint8_t **out, size_t *size,
                           CoreError *error)
{
    return fmt_zx_tap_to_dsk(in.data, in.size, out, size, error);
}

/* A binary as AMSDOS's program on a disk, started where it loads (z88dk's start-up). */
static CoreStatus binToAmsdos(const IDEConversionInput &in, uint8_t **out, size_t *size,
                              CoreError *error)
{
    return fmt_cpc_amsdos_dsk(in.name, in.data, in.size, (uint16_t)in.address,
                              (uint16_t)in.address, out, size, error);
}

/* Programs the IDE makes of the toolchain's: the Spectrum's TR-DOS or +3DOS disk of its tape;
 * the CPC's AMSDOS disk of a binary (z88dk's appmake cannot make it of a program whose
 * debugging records are long: it reads them from the map). z88dk's code starts at 1200h. */
static const IDEProgramConversion CONVERSIONS[] = {
    { "zxspectrum", NULL, "zx.output", "trd", "tap", "Making a TR-DOS disk", tapToTrd, NULL, 0 },
    { "zxspectrum", NULL, "zx.output", "dsk", "tap", "Making a +3DOS disk", tapToDsk, NULL, 0 },
    { "amstradcpc", "z88dk", "cpc.output", "dsk", "bin", "Making an AMSDOS disk", binToAmsdos,
      "cpc.org", 0x1200u },
};

static const struct {
    const char *id;
    const char *name;
} PLATFORMS[] = {
    { "msdos", "MS-DOS" },
    { "zxspectrum", "ZX Spectrum" },
    { "amstradcpc", "Amstrad CPC" },
};

/* ---- Platforms ------------------------------------------------------------------ */

/* Platform `id`'s index, or -1. */
static int findPlatform(const char *id)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(PLATFORMS); i++) {
        if (strcmp(PLATFORMS[i].id, id) == 0) {
            return (int)i;
        }
    }
    return -1;
}

bool IDEToolchains::inList(const char *list, const char *platform)
{
    size_t length = strlen(platform);
    const char *p = list;
    while (*p) {
        size_t n = strcspn(p, ";");
        if (n == length && strncmp(p, platform, n) == 0) {
            return true;
        }
        p += n + (p[n] == ';');
    }
    return false;
}

const char *IDEToolchains::platformName(const char *id)
{
    int i = findPlatform(id);
    return i >= 0 ? PLATFORMS[i].name : id;
}

bool IDEToolchains::isPlatform(const char *id)
{
    return findPlatform(id) >= 0;
}

int IDEToolchains::platformCount()
{
    return (int)CORE_ARRAY_COUNT(PLATFORMS);
}

const char *IDEToolchains::platformId(int index)
{
    CORE_ASSERT(index >= 0 && index < platformCount());
    return PLATFORMS[index].id;
}

int IDEToolchains::platformToolchains(const char *platform, const IDEToolchain **out, int max)
{
    int i, n = 0;
    for (i = 0; i < count() && n < max; i++) {
        if (strcmp(TOOLCHAINS[i].platform, platform) == 0) {
            out[n++] = &TOOLCHAINS[i];
        }
    }
    return n;
}

/* Appends `item` to `out` (`n` of `max` there) unless it is there. */
static int addOnce(const char **out, int n, int max, const char *item)
{
    int j;
    for (j = 0; j < n; j++) {
        if (strcmp(out[j], item) == 0) {
            return n;
        }
    }
    if (n < max) {
        out[n++] = item;
    }
    return n;
}

int IDEToolchains::platformAssemblers(const char *platform, const char **out, int max)
{
    const IDEToolchain *mine[16];
    int i, s, n = 0, count = platformToolchains(platform, mine, (int)CORE_ARRAY_COUNT(mine));
    for (i = 0; i < count; i++) {
        for (s = 0; s < mine[i]->stepCount; s++) {
            if (mine[i]->steps[s].assembler) {
                n = addOnce(out, n, max, mine[i]->steps[s].assembler);
            }
        }
    }
    return n;
}

int IDEToolchains::platformTools(const char *platform, const IDEToolInfo **out, int max)
{
    int i, n = 0;
    for (i = 0; i < IDETools::count() && n < max; i++) {
        if (IDETools::buildsFor(IDETools::at(i), platform)) {
            out[n++] = &IDETools::at(i);
        }
    }
    return n;
}

/* ---- Profiles ------------------------------------------------------------------- */

int IDEToolchains::count()
{
    return (int)CORE_ARRAY_COUNT(TOOLCHAINS);
}

const IDEToolchain &IDEToolchains::at(int index)
{
    CORE_ASSERT(index >= 0 && index < count());
    return TOOLCHAINS[index];
}

const IDEToolchain *IDEToolchains::find(const char *platform, const char *id)
{
    int i;
    for (i = 0; i < count(); i++) {
        if (strcmp(TOOLCHAINS[i].platform, platform) == 0 && strcmp(TOOLCHAINS[i].id, id) == 0) {
            return &TOOLCHAINS[i];
        }
    }
    return NULL;
}

const IDEToolchain *IDEToolchains::ofTool(const IDEToolInfo &tool)
{
    int i, s;
    for (i = 0; i < count(); i++) {
        if (strcmp(TOOLCHAINS[i].id, tool.id) == 0) {
            return &TOOLCHAINS[i];
        }
    }
    for (i = 0; i < count(); i++) {
        for (s = 0; s < TOOLCHAINS[i].stepCount; s++) {
            if (strcmp(TOOLCHAINS[i].steps[s].tool, tool.id) == 0) {
                return &TOOLCHAINS[i];
            }
        }
    }
    return NULL;
}

bool IDEToolchains::builds(const IDEToolchain &toolchain, const char *path)
{
    for (int i = 0; i < toolchain.stepCount; i++) {
        if (toolchain.steps[i].sources && matches(toolchain.steps[i].sources, path)) {
            return true;
        }
    }
    return false;
}

/* Whether a profile of `platform` takes `path`. */
static bool platformBuilds(const char *platform, const char *path)
{
    for (int i = 0; i < IDEToolchains::count(); i++) {
        const IDEToolchain &t = IDEToolchains::at(i);
        if (strcmp(t.platform, platform) == 0 && IDEToolchains::builds(t, path)) {
            return true;
        }
    }
    return false;
}

const char *IDEToolchains::platformFor(const char *path, const char *preferred)
{
    if (platformBuilds(preferred, path)) {
        return preferred;
    }
    for (int i = 0; i < platformCount(); i++) {
        if (platformBuilds(platformId(i), path)) {
            return platformId(i);
        }
    }
    return preferred;
}

bool IDEToolchains::matches(const char *patterns, const char *path)
{
    CoreStr     name = core_path_filename(core_str_from_cstr(path));
    const char *p = patterns;

    while (*p) {
        const char *end = strchr(p, ';');
        size_t      len = end ? (size_t)(end - p) : strlen(p);
        if (core_path_match(core_str_make(p, len), name, true)) {
            return true;
        }
        p += end ? len + 1 : len;
    }
    return false;
}

bool IDEToolchains::optionTakes(const IDEToolchainOption &row, const CoreJsonValue &value)
{
    if (!row.value) {
        return true;
    }
    if (value.type == CORE_JSON_BOOL) {
        return strcmp(row.value, value.as.boolean ? "true" : "false") == 0;
    }
    return value.type == CORE_JSON_STRING && strcmp(row.value, value.as.string.ptr) == 0;
}

const IDEToolInfo *IDEToolchains::libraryOf(const IDEToolchainOption &row)
{
    const char *at = strstr(row.arguments, "${root:"), *end;
    char        id[32];
    if (at == NULL || (end = strchr(at, '}')) == NULL || (size_t)(end - at - 7) >= sizeof id) {
        return NULL;
    }
    memcpy(id, at + 7, (size_t)(end - at - 7));
    id[end - at - 7] = '\0';
    return IDETools::find(id);
}

/* The first row of `toolchain` that names a library: `library` (NULL: any), for `setting`
 * (NULL: any); or NULL. */
static const IDEToolchainOption *libraryRow(const IDEToolchain &toolchain, const char *setting,
                                            const IDEToolInfo *library)
{
    for (int s = 0; s < toolchain.stepCount; s++) {
        const IDEToolchainOption *lists[2] = { toolchain.steps[s].options,
                                               toolchain.steps[s].after };
        for (int l = 0; l < 2; l++) {
            for (const IDEToolchainOption *row = lists[l]; row && row->setting; row++) {
                const IDEToolInfo *named = IDEToolchains::libraryOf(*row);
                if (named && (!library || named == library) &&
                    (!setting || strcmp(row->setting, setting) == 0)) {
                    return row;
                }
            }
        }
    }
    return NULL;
}

/* The library the rows of `setting` name in `toolchain` (dos.allegro: Allegro), or NULL. */
static const IDEToolInfo *settingLibrary(const IDEToolchain &toolchain, const char *setting)
{
    const IDEToolchainOption *row = libraryRow(toolchain, setting, NULL);
    return row ? IDEToolchains::libraryOf(*row) : NULL;
}

bool IDEToolchains::usesLibrary(const IDEToolchain &toolchain, const IDEToolInfo &library)
{
    return libraryRow(toolchain, NULL, &library) != NULL;
}

int IDEToolchains::libraryNeeds(const IDEToolInfo &library, const IDEToolInfo **out, int max)
{
    int n = 0;
    for (int t = 0; t < count(); t++) {
        const IDEToolchain &tc = at(t);
        for (const IDEToolchainRequirement *r = tc.requirements; r->setting; r++) {
            const IDEToolInfo *needed;
            bool               known = false;
            if (strcmp(r->needsValue, "!none") != 0 ||
                settingLibrary(tc, r->setting) != &library ||
                (needed = settingLibrary(tc, r->needs)) == NULL) {
                continue;
            }
            for (int i = 0; i < n; i++) {
                known = known || out[i] == needed;
            }
            if (!known && n < max) {
                out[n++] = needed;
            }
        }
    }
    return n;
}

bool IDEToolchains::holds(const char *when, const IDEResolvedConfig *config)
{
    const char *p = when;
    if (!when || !config) {
        return true;
    }
    while (*p) {
        const char *end = p, *equals = NULL, *value;
        char        key[64];
        bool        other;
        size_t      len;
        while (*end && *end != ' ') {
            equals = equals == NULL && *end == '=' ? end : equals;
            end++;
        }
        len = equals ? (size_t)(equals - p) : 0;
        if (len == 0 || len >= sizeof key) {
            return false;
        }
        memcpy(key, p, len);
        key[len] = '\0';
        value = config->value(key) ? config->string(key) : NULL;
        other = equals[1] == '!';   /* "!none": anything but none */
        len = (size_t)(end - equals - 1 - (other ? 1 : 0));
        if (!value || ((strlen(value) == len && memcmp(value, equals + 1 + other, len) == 0) ==
                       other)) {
            return false;
        }
        p = *end ? end + 1 : end;
    }
    return true;
}

bool IDEToolchains::applies(const IDEToolchainOption &row, const IDEResolvedConfig &config)
{
    const CoreJsonValue *value = config.value(row.setting);
    return value && optionTakes(row, *value) && holds(row.when, &config);
}

const IDEToolchainStep *IDEToolchains::compileStep(const IDEToolchain &toolchain,
                                                   const char *path, const char *assembler,
                                                   const IDEResolvedConfig *config)
{
    int i;
    for (i = 0; i < toolchain.stepCount; i++) {
        const IDEToolchainStep &s = toolchain.steps[i];
        if (s.kind == IDE_STEP_COMPILE && matches(s.sources, path) &&
            (!s.assembler || (assembler && strcmp(s.assembler, assembler) == 0)) &&
            holds(s.when, config)) {
            return &s;
        }
    }
    return NULL;
}

const IDEProgramConversion *IDEToolchains::conversion(const IDEToolchain &toolchain,
                                                      const IDEResolvedConfig &config)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(CONVERSIONS); i++) {
        const IDEProgramConversion &c = CONVERSIONS[i];
        const char *value;
        if (strcmp(c.platform, toolchain.platform) == 0 &&
            (c.toolchain == NULL || strcmp(c.toolchain, toolchain.id) == 0) &&
            config.value(c.setting) &&
            (value = config.string(c.setting)) != NULL && strcmp(value, c.value) == 0) {
            return &c;
        }
    }
    return NULL;
}

bool IDEToolchains::usesMain(const IDEToolchain &toolchain, const IDEResolvedConfig *config)
{
    return !toolchain.entry && step(toolchain, IDE_STEP_PROGRAM, config) != NULL;
}

const IDEToolchainStep *IDEToolchains::step(const IDEToolchain &toolchain, IDEStepKind kind,
                                            const IDEResolvedConfig *config)
{
    int i;
    for (i = 0; i < toolchain.stepCount; i++) {
        if (toolchain.steps[i].kind == kind && holds(toolchain.steps[i].when, config)) {
            return &toolchain.steps[i];
        }
    }
    return NULL;
}
