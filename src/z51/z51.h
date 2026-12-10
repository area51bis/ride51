/*
 * z51/z51.h - The Z51 compiler (14-z51-language.md, 06 §5).
 *
 * Z51 is a language for the Z80. The compiler writes assembly for its own
 * assembler (z51_asm.h), which makes the program's image: one compilation
 * per program, no linker; split by responsibility (src/z51/README.md).
 *
 * Files are read only through the reader the caller gives (the library
 * touches no file system); the outputs (.sna, .tap, .bin, the map) are
 * bytes the caller writes.
 *
 * Ownership: the compiler owns everything it returns; pointers stay valid
 * until z51_destroy. Thread-safety: none; one compiler per thread. Compile
 * once per compiler.
 */
#ifndef Z51_Z51_H
#define Z51_Z51_H

#include "core/defs.h"
#include "core/str.h"
#include "z51/z51_asm.h"

CORE_EXTERN_C_BEGIN

typedef struct Z51 Z51;

typedef struct Z51Message {
    const char *file;          /* as it was opened; "" for none */
    int         line, col;     /* 1-based; 0 for none */
    bool        warning;
    char        text[200];
    bool        info;          /* information, neither an error nor a warning (warning false):
                                  what an imm parameter costs (D-071); "info" on the command
                                  line */
} Z51Message;

/* A source line that made bytes. */
typedef struct Z51Line {
    int      file;             /* z51_file_name */
    int      line;
    uint16_t address;
    uint16_t length;
    int      bank;             /* in a bank { }: the 128K's bank at C000h it runs in; -1: the
                                  memory always there */
    int      copy;             /* code a line makes more than once (an inline fn's body where
                                  called, an #include'd file): which copy (1, 2...); 0: its only
                                  code */
} Z51Line;

Z51 *z51_create(Z51AsmReader reader, void *user);
void z51_destroy(Z51 *r);

/* A folder where import and #include look after the importing file's (the
 * project's folders). */
void z51_add_path(Z51 *r, const char *dir);
/* Files through external commands (D-102): `embed "f" | "cmd args"` (the output as bytes) and
 * `#include "f" | "cmd args"` (the output as Z51 source), chained with more `|`. The compiler
 * splits each command into words (single quotes keep spaces in one), puts the machine's name for
 * {machine} and a define's value for {NAME}; {file} is the input's path, which only the runner
 * knows. The runner finds the input (`dirs`, in order: the naming file's folder, then the
 * project's), runs the commands (the first's standard input the file, unless it names {file};
 * each next one's the last one's output) and gives the last one's output (core_free it), or NULL
 * and *error (core_free it) why not. Without a runner such a file is an error. */
typedef struct Z51Command {
    const char        *input;      /* the file or folder as the program writes it */
    const char *const *dirs;       /* where it is looked for, in order */
    int                ndirs;
    const char *const *const *argv;   /* each command's words, NULL-terminated */
    int                ncommands;
} Z51Command;
typedef char *(*Z51Runner)(void *user, const Z51Command *c, size_t *length, char **error);
void z51_set_runner(Z51 *r, Z51Runner runner, void *user);
/* Where the program starts (the profile's, 8000h on the Spectrum, by default). */
void z51_set_org(Z51 *r, uint16_t org);
/* Where the code runs (14 §E): from the ROM (`rom`: the variables in the RAM, those with a
 * value copied there by the start-up; imm parameters plain ones) or in the RAM (a cartridge
 * copies it there). Only a profile with rom_org has the choice; by default its in_rom. */
void z51_set_code(Z51 *r, bool rom);
/* The program's name ("PROGRAM" by default): its files' on a CPC's tape or disk, which its
 * start-up loads its banks from by name (D-087). */
void z51_set_name(Z51 *r, const char *name);
/* The file may be a module read on its own (an editor's reading of screen.z51): without a main it
 * is no error, and every function of the file is made as if called (each line's T-states, its
 * code generation's messages); with one it is a program as always. */
void z51_allow_module(Z51 *r);
/* The machines a program is compiled for (14 §E, D-085), each a profile. */
typedef enum Z51Machine {
    Z51_ZX48,                  /* the default */
    Z51_ZX128,                 /* the 128K: bank { } */
    Z51_CPC464,
    Z51_CPC6128,
    Z51_MSX1,                  /* an MSX1 with 64 KB of RAM (D-098) */
    Z51_MSX2,                  /* an MSX2: its V9938, SCREEN 5 (D-100) */
    Z51_SMS,                   /* the Master System: a cartridge, 8 KB of RAM (D-099) */
    Z51_MACHINE_COUNT
} Z51Machine;

typedef enum Z51Family {
    Z51_SPECTRUM,
    Z51_CPC,
    Z51_MSX,
    Z51_MASTER_SYSTEM
} Z51Family;

/* A machine's banks for bank { } (14 §E, D-087): one at a time in a window of 16 KB. */
typedef struct Z51Banks {
    const char *machine;       /* in messages: "the 128K", "the 6128" */
    uint16_t    window;        /* where a bank is paged in: C000h, 4000h */
    uint8_t     first, last;   /* the banks bank { } takes */
    uint8_t     always;        /* those always in memory, a bit each (the 128K's 2 and 5) */
    uint16_t    port;          /* the paging's port: 7FFDh; 7F00h (the Gate Array) */
    uint8_t     start;         /* the paging at the start, its bank bits 0 (the bank ORed in) */
    uint8_t     home;          /* the bank the window shows with none paged in */
} Z51Banks;

typedef struct Z51Profile {
    const char     *name;      /* --machine's: "zx48" */
    Z51Family       family;    /* its start-up, its outputs */
    const char     *library;   /* its library's folder (lib/<library>): "zx", "cpc" */
    const char     *outputs;   /* the programs it makes, by extension, ';' between; the first
                                  z51c's default */
    uint16_t        org;       /* where the code starts by default */
    uint32_t        top;       /* the memory's end the program has: its stack's top */
    uint32_t        loaded;    /* where what a tape or disk loads must end (the CPC's firmware) */
    uint32_t        rom_top;   /* the top with import "rom" (the Spectrum's user graphics) */
    const Z51Banks *banks;     /* bank { }; NULL: none */
    const char     *ack;       /* the interrupt fn's first lines after it keeps AF: the interrupt
                                  acknowledged (the MSX's VDP status, kept where the BIOS keeps
                                  it); NULL none */
    int32_t         rom_org;   /* the code in the ROM (z51_set_code): where it starts by default;
                                  -1: the code always runs in RAM */
    uint16_t        ram;       /* the code in the ROM: where the variables go (the RAM's start) */
    uint16_t        rom_end;   /* the code in the ROM: where it ends at most (a header after) */
    bool            in_rom;    /* the code in the ROM by default */
    uint8_t         modes;     /* its screen modes (D-085), a bit each: those `any` gives */
    int8_t          start_mode;   /* the mode a program starts in by default; -1: none */
    bool            v9938;     /* the MSX2's VDP: its registers 8, 9 and 14 set too */
} Z51Profile;

const Z51Profile *z51_profile(Z51Machine machine);
/* --machine's names: false if `name` is none. */
bool z51_machine_named(const char *name, Z51Machine *machine);

/* The colors the start-ups give: the CPC's pens 0-15 and its border, as the Gate Array's
 * hardware colors; the Master System's palettes (the background's and the sprites' the same),
 * 6 bits a color. imgconv makes images in them. */
extern const uint8_t z51_cpc_start_inks[17];
extern const uint8_t z51_sms_start_palette[16];
void z51_set_machine(Z51 *r, Z51Machine machine);
const Z51Profile *z51_machine_profile(const Z51 *r);
/* B-10: where the code has several good translations, which one. balanced (the
 * default) takes fixed rules measured on the benchmark; speed the fewest T-states, size
 * the fewest bytes, by the instructions' costs. */
typedef enum Z51Optimize {
    Z51_OPTIMIZE_BALANCED,
    Z51_OPTIMIZE_SPEED,
    Z51_OPTIMIZE_SIZE
} Z51Optimize;
void z51_set_optimize(Z51 *r, Z51Optimize mode);
/* A #define from outside (the project's configuration), before compiling;
 * has_value false: defined without a number. */
void z51_define(Z51 *r, const char *name, bool has_value, int32_t value);

/* The value of a screen mode's define given as `any` (-D CPC_MODE=any): the mode chosen as the
 * program runs (D-085). */
#define Z51_MODE_ANY (-1)

/* A define's value as written after `=`: a number, or `any` (Z51_MODE_ANY). */
int32_t z51_define_value(const char *text);

/* ---- The compiler's options as a command line writes them (z51's; the IDE's builds) ---- */

#define Z51_MAX_OPTION_LIST 32

/* What -O, -D, -I, --org, --machine and --code say; the texts are borrowed from the words read. */
typedef struct Z51Options {
    Z51Machine  machine;
    Z51Optimize optimize;
    int         org;           /* -1: the default */
    int         code;          /* --code: 1 rom, 0 ram, -1 the profile's */
    const char *defines[Z51_MAX_OPTION_LIST];   /* NAME or NAME=N */
    const char *includes[Z51_MAX_OPTION_LIST];
    int         ndefines, nincludes;
} Z51Options;
void z51_options_init(Z51Options *o);
/* The compiler's option at argv[i], its value the next word or glued to a one-letter name
 * (-Ospeed, -DNAME=1): the words it took (1 or 2); 0 when argv[i] is not one of them (a word the
 * caller reads: -o, --debug, the source); -1 when its value is missing or wrong, `err` (cap bytes)
 * saying so. */
int z51_options_parse(Z51Options *o, int argc, const char *const *argv, int i, char *err,
                      size_t cap);
/* `o` given to `r` before compiling: the machine, the mode, org, folders and defines. */
void z51_options_apply(Z51 *r, const Z51Options *o);

/* ---- The program's names, for an editor (completion, hover, go to definition) ---- */

typedef enum Z51SymbolKind {
    Z51_SYMBOL_FN,
    Z51_SYMBOL_VAR,
    Z51_SYMBOL_CONST,
    Z51_SYMBOL_STRUCT,
    Z51_SYMBOL_ENUM,
    Z51_SYMBOL_BITS,
    Z51_SYMBOL_TYPE,           /* type X = ... */
    Z51_SYMBOL_FIELD,
    Z51_SYMBOL_ENUMVAL,
    Z51_SYMBOL_PARAM,
    Z51_SYMBOL_LOCAL
} Z51SymbolKind;

typedef struct Z51Symbol {
    const char *name;
    int  kind;                 /* Z51SymbolKind */
    char type[120];            /* its type ("*Sprite", "byte[8]"); a function: its result ("" none);
                                  a type: what it names; an enum's value or a constant without a
                                  type: its value */
    char params[200];          /* a function: "x: byte, y: byte" */
    int  file, line, col;      /* z51_file_name; 1-based */
    int  from, to;             /* a function: the lines of its body; a parameter, a local: where
                                  it is seen */
    int  parent;               /* a field, an enum's value: its struct / bits / enum; a parameter,
                                  a local: its function */
    int  members;              /* what `.` after it offers: the struct / bits (through pointers
                                  and arrays) or, for an enum's name, the enum; -1 */
    bool seen;                 /* named from the file analyzed (its own, or public in a module
                                  it imports) */
    const char *doc;           /* the /// lines above its declaration, joined by spaces, an
                                  empty /// line ending a paragraph ('\n'); "" none */
} Z51Symbol;

/* The file read, parsed and checked as the start of a program, nothing
 * made: its names and those of the modules it imports, also when there are
 * errors (as far as they could be read). */
bool z51_analyze_file(Z51 *r, const char *path);
size_t z51_symbol_count(const Z51 *r);
/* What a module's text says it is: its first lines' /// comments, joined as a symbol's doc is
 * (Z51Symbol.doc), appended to `out` (nothing when it starts otherwise). */
void z51_module_doc(const char *text, CoreStrBuf *out);
const Z51Symbol *z51_symbol_at(const Z51 *r, size_t i);

/* True without errors. */
bool z51_compile_file(Z51 *r, const char *path);
bool z51_compile_text(Z51 *r, const char *name, const char *text);

size_t z51_error_count(const Z51 *r);
size_t z51_message_count(const Z51 *r);
const Z51Message *z51_message_at(const Z51 *r, size_t i);

/* The assembly the compiler wrote (also after errors, as far as it got). */
const char *z51_listing(const Z51 *r);
/* Where each line of z51_listing came from (false: none, the compiler's own),
 * and which copy of it (Z51Line.copy). */
size_t z51_listing_line_count(const Z51 *r);
bool z51_listing_line_source(const Z51 *r, size_t i, int *file, int *line);
int z51_listing_line_copy(const Z51 *r, size_t i);

/* The assembled program: memory, symbols (NULL when it was not assembled). */
const Z51Asm *z51_assembler(const Z51 *r);
uint16_t z51_start(const Z51 *r);
/* A .sna that starts the program: a 48K one, or a 128K one for the 128K, or a CPC's (its
 * 64K, the start-up's hardware); z51_sna_size bytes. */
size_t z51_sna_size(const Z51 *r);
void z51_make_sna(const Z51 *r, uint8_t *out);
/* The program has things in banks (a .bin cannot hold it: z51_make_bin gives 0). */
bool z51_has_banks(const Z51 *r);
/* A .tap that loads and starts the program from BASIC (LOAD ""): its length
 * (0: `cap` too small). */
size_t z51_make_tap(const Z51 *r, const char *name, uint8_t *out, size_t cap);
/* The memory from the lowest address used to the highest, and where it goes. */
size_t z51_make_bin(const Z51 *r, uint8_t *out, size_t cap, uint16_t *start);

/* The program as file `format`, one of its profile's outputs ("sna", "tap", "bin" on the
 * Spectrum; "cdt", "dsk", "sna", "bin" on the CPC), named `name` where the format keeps a
 * name (a tape's, a disk's file): `*out` from core_alloc, `*size` its bytes. False with why
 * in `why` (`cap` bytes). */
bool z51_make_output(const Z51 *r, const char *format, const char *name, uint8_t **out,
                     size_t *size, char *why, size_t cap);

/* The map, one symbol per line (from core_alloc, the caller frees it; NULL
 * before assembling): "name = $ADDR ; kind, bytes, bank, file, locals,
 * calls...", kind fn / rt (a runtime routine) / var / const / data (a
 * literal) / at (a variable at a fixed address) / label (one of an asm { }
 * or import asm); bank - when none; locals: a function's frame (bytes);
 * calls: what its code calls or jumps to outside itself. */
char *z51_make_map(const Z51 *r);

/* What the program takes: the memory always there (code, data, locals, the
 * interrupt's table, what is left for the stack) and each bank, a line each
 * ("Memory 8000h-8F3Ah, ..."); its length. */
size_t z51_memory_summary(const Z51 *r, char *out, size_t cap);

size_t z51_file_count(const Z51 *r);
const char *z51_file_name(const Z51 *r, int i);
/* Whether file i is a command's output ("input | command"), no file on disk. */
bool z51_file_is_output(const Z51 *r, int i);
/* A command's output's: the file, line and column (1-based) of the `#include` or `embed` whose
 * commands made it (the first, when more run the same); false for any other file. */
bool z51_file_made_at(const Z51 *r, int i, int *file, int *line, int *col);
/* Whether `line` (1-based) of file `file` is left out by the preprocessor (in an #if's branch not
 * taken, the directives that open, change and close such branches included; those of a branch
 * whose #if is read are not), as the file was first read. */
bool z51_line_inactive(const Z51 *r, int file, int line);
size_t z51_line_count(const Z51 *r);
const Z51Line *z51_line_at(const Z51 *r, size_t i);

/* ---- Debugging: the program's types and variables (after a compilation without errors) ---- */

typedef enum Z51DebugKind {
    Z51_DEBUG_BYTE,
    Z51_DEBUG_WORD,
    Z51_DEBUG_BOOL,
    Z51_DEBUG_PTR,
    Z51_DEBUG_ARRAY,
    Z51_DEBUG_STRUCT,
    Z51_DEBUG_ENUM
} Z51DebugKind;

typedef struct Z51DebugField {
    const char *name;
    int type;                  /* an index of z51_debug_types */
    int off;
} Z51DebugField;

typedef struct Z51DebugValue {
    const char *name;
    int value;
} Z51DebugValue;

typedef struct Z51DebugType {
    int kind;                  /* Z51DebugKind */
    const char *name;          /* byte, word, bool; a struct's, an enum's, a bits' (a byte or
                                  a word) */
    int size;
    int elem, n;               /* a pointer's and an array's element (an index); an array's count */
    const Z51DebugField *fields;
    int nfields;
    const Z51DebugValue *values;
    int nvalues;
} Z51DebugType;

typedef struct Z51DebugVar {
    const char *name;
    int type;
    uint16_t addr;
    bool param;
    int bank;                  /* a global in a bank { }: its bank (RAM n); -1 none */
    const char *reg;           /* a local kept in a register: "b", "c", "d", "e", "ixh", "ixl",
                                  "bc", "de"; NULL in memory */
    uint16_t live_lo, live_hi; /* in a register: the code where it holds the variable [lo, hi);
                                  0, 0 none */
    bool gone;                 /* a local the compiler took out (every write of it: nothing read
                                  it back) */
} Z51DebugVar;

typedef struct Z51DebugFunc {
    const char *name;
    uint16_t lo, hi;           /* its code: [lo, hi) */
    const Z51DebugVar *vars;   /* parameters, then locals (a for ... in's element: a pointer
                                  to it) */
    int nvars;
    int file, line;
    int bank;                  /* in a bank { }: its bank; -1 none */
    bool interrupt;            /* the interrupt fn: entered by IM 2, not called */
    int32_t far, far_end;      /* where calls from outside its bank go: [far, far_end)
                                  (@far.name: its bank paged in, the call, back through
                                  @farret); -1 none */
} Z51DebugFunc;

/* A source line's code, its T-states: the fewest (jumps not taken, loops of one turn) and the
 * most (taken; a block instruction's repeating turn); a line whose code is made more than once
 * (an inline fn's body, an #include'd file): the range over its copies. Data lines have none. */
typedef struct Z51LineCost {
    int file, line;
    int lo, hi;
} Z51LineCost;

size_t z51_line_costs(const Z51 *r, const Z51LineCost **out);

size_t z51_debug_types(const Z51 *r, const Z51DebugType **out);
/* The debug information as JSON (files, types, globals, functions with their variables, the
 * line table, each line's T-states); the names (z51_analyze_file) as JSON. From core_alloc; the
 * caller frees them. */
char *z51_debug_json(const Z51 *r);
char *z51_symbols_json(const Z51 *r);
size_t z51_debug_globals(const Z51 *r, const Z51DebugVar **out);
size_t z51_debug_funcs(const Z51 *r, const Z51DebugFunc **out);

CORE_EXTERN_C_END

#endif /* Z51_Z51_H */
