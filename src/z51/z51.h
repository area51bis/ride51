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
    int         file_id;       /* its z51_file_name index; -1 for none */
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
/* A folder of the standard library, after the project's: one of those folders, but not where a
 * command's inputs are looked for (D-133). */
void z51_add_library(Z51 *r, const char *dir);
/* Those folders, in their order (the documentation's images are looked for there too, D-123). */
int z51_path_count(const Z51 *r);
const char *z51_path_at(const Z51 *r, int i);
/* Files through external commands (D-102, D-133): `#include output "cmd args"` (the output as
 * Z51 source) and `embed output "cmd args"` (the output as bytes), chained with `|`. The compiler
 * splits each command into words (single quotes keep spaces in one) and puts the machine's name
 * for {machine} and a define's value for {NAME}. The runner takes as an input each word after a
 * command's program that names a file or folder (looked for in `dirs`, in order: the naming
 * file's folder, the include folders, then the project's), gives the command its whole path,
 * runs the commands (the first's standard input none, each next one's the last one's output)
 * and gives the last one's output (core_free it), or NULL and *error (core_free it) why not;
 * the first input's whole path it puts in *found (core_alloc'd, the compiler frees it; NULL
 * without one). Without a runner such a file is an error. */
#define Z51_MAX_COMMANDS 8   /* in a row */
typedef struct Z51Command {
    const char *const *dirs;       /* where its inputs are looked for, in order */
    int                ndirs;
    const char *const *const *argv;   /* each command's words, NULL-terminated */
    int                ncommands;
    char             **found;      /* the first input's whole path (the runner sets it) */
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
    Z51_GG,                    /* the Game Gear: the Master System's, its LCD and palette (D-118) */
    Z51_SG1000,                /* the SG-1000: a cartridge, a TMS9918A, 1 KB of RAM (D-122) */
    Z51_SC3000,                /* the SC-3000: the SG-1000's, 2 KB of RAM, a keyboard */
    Z51_COLECO,                /* the ColecoVision: a cartridge from 8000h, 1 KB of RAM (D-127) */
    Z51_NES,                   /* the NES: a 6502, an NROM cartridge, 2 KB of RAM (D-129) */
    Z51_C64,                   /* the Commodore 64: a 6510, a PRG in its RAM (D-139) */
    Z51_SNES,                  /* the SNES: a 65816, a LoROM cartridge, 8 KB of its RAM (D-141) */
    Z51_ZX81,                  /* the ZX81 with 16 KB: a .p, the program in a REM line (D-146) */
    Z51_ATARI,                 /* the Atari XL/XE: a 6502, a XEX in its 64 KB of RAM (D-150) */
    Z51_GB,                    /* the Game Boy (and Color): an SM83, a 32 KB cartridge (D-154) */
    Z51_MACHINE_COUNT
} Z51Machine;

typedef enum Z51Family {
    Z51_SPECTRUM,
    Z51_CPC,
    Z51_MSX,
    Z51_MASTER_SYSTEM,
    Z51_GAME_GEAR,
    Z51_SG_1000,
    Z51_COLECOVISION,
    Z51_NES_FAMILY,
    Z51_C64_FAMILY,
    Z51_SNES_FAMILY,
    Z51_ZX81_FAMILY,
    Z51_ATARI_FAMILY,
    Z51_GAME_BOY,
    Z51_FAMILY_COUNT   /* the tables by family have a row each */
} Z51Family;

/* A machine's banks for bank { } (14 §E, D-087): one at a time in a window of 16 KB (the SNES's:
 * each of 32 KB in a bank of its own, D-141). */
typedef struct Z51Banks {
    const char *machine;       /* in messages: "the 128K", "the 6128", "the cartridge" */
    const char *device;        /* the assembly's DEVICE for them: "amstradcpc6128" */
    uint16_t    window;        /* where a bank is paged in: C000h, 4000h, 8000h */
    uint8_t     first, last;   /* the banks bank { } takes */
    uint8_t     always;        /* those always in memory, a bit each (the 128K's 2 and 5) */
    uint16_t    port;          /* the paging's port: 7FFDh; 7F00h (the Gate Array); 0: `reg` */
    uint16_t    reg;           /* the paging's register in memory: FFFFh (the Sega mapper's) */
    uint8_t     mask;          /* the paging's bank bits: 07h; FFh the whole value */
    uint8_t     start;         /* the paging at the start, its bank bits 0 (the bank ORed in) */
    uint8_t     home;          /* the bank the window shows with none paged in */
    bool        rom;           /* the banks are a cartridge's ROM: code and constants (the
                                  program's code in the ROM too where it may be in the RAM) */
    uint16_t    kept;          /* with import "rom", where the ROM keeps the paging (the 128's
                                  BANKM, 5B5Ch); 0: the program's @bankm */
    uint16_t    tail;          /* bytes at each bank's end it cannot hold (the MMC1's @reset and
                                  vectors in every bank) */
    uint16_t    size;          /* a bank's bytes: 4000h, the SNES's 8000h */
} Z51Banks;

/* The NES's cartridges (D-134): NROM (no banks), and the mappers whose 16 KB banks bank { } pages
 * in at 8000h, the last 16 KB fixed at C000h (the code outside banks, the start-up, the NMI). */
typedef enum Z51Mapper {
    Z51_NROM,
    Z51_UXROM,
    Z51_MMC1,
    Z51_MMC3,
    Z51_MAPPER_COUNT
} Z51Mapper;

typedef struct Z51NesMapper {
    const char *name;          /* --mapper's: "uxrom" */
    uint8_t     ines;          /* the iNES header's mapper */
    const char *reset;         /* @reset's lines before it jumps to @start: the last bank at
                                  C000h whatever the mapper powered on as; NULL none (@start) */
    const char *init;          /* the start-up's first lines: the mapper set (the CHR its 8 KB of
                                  RAM, the mirroring vertical, the PRG RAM on) */
    const char *data;          /* the start-up's data, in the tail; NULL none */
    const char *page;          /* @page: A the bank paged in at 8000h and kept in @bankm first
                                  (an NMI's paging puts it back), X and Y kept */
    bool        table;         /* @page writes over @page.banks (db 0, 1, ... the last bank):
                                  the bus's conflicts */
} Z51NesMapper;

/* The CPU a program's code is for (D-129): its generator, its assembler's instructions. */
typedef enum Z51Cpu {
    Z51_CPU_Z80,
    Z51_CPU_6502,
    Z51_CPU_65816,             /* D-141: the 6502's generator, in native mode */
    Z51_CPU_SM83,              /* D-154: the Z80 family's generator, its lines made the SM83's */
    Z51_CPU_COUNT
} Z51Cpu;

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
    int32_t         rom_end;   /* the code in the ROM: where it ends at most (a header after) */
    bool            in_rom;    /* the code in the ROM by default */
    uint8_t         modes;     /* its screen modes (D-085), a bit each: those `any` gives */
    int8_t          start_mode;   /* the mode a program starts in by default; -1: none */
    bool            v9938;     /* the MSX2's VDP: its registers 8, 9 and 14 set too */
    bool            keyboard;  /* the SC-3000's 8255 set at the start (its keyboard, its pads) */
    bool            nmi;       /* the interrupt is the NMI (the ColecoVision's VDP): the
                                  interrupt fn ends with RETN */
    uint16_t        rom_start; /* where the cartridge's ROM is seen (the ColecoVision's 8000h) */
    Z51Cpu          cpu;
    uint8_t         zp;        /* the 6502's: the zero page's first byte the program has */
    const Z51NesMapper *mapper;   /* the NES's cartridge; NULL on the other machines */
    const char     *rom_end_is;   /* what is at rom_end, said when the ROM's code passes it;
                                     NULL: the header under 8000h, else the cartridge's end */
    bool            rom_ix;    /* IX the ROM's (the ZX81's display): the code never uses it */
    bool            called;    /* the interrupt fn called by the start-up's frame hook (the
                                  ZX81's): the registers kept there, it ends with RET */
} Z51Profile;

const Z51Profile *z51_profile(Z51Machine machine);
/* --machine's names: false if `name` is none. */
bool z51_machine_named(const char *name, Z51Machine *machine);
/* The NES's cartridge (D-134; after z51_set_machine): its profile with that mapper's banks; on
 * another machine an error when compiling. */
void z51_set_mapper(Z51 *r, Z51Mapper mapper);
/* Far pointers (D-142, --pointers far; after z51_set_machine): on the SNES a data pointer of 3
 * bytes, its address and its bank; on another machine an error. */
void z51_set_far_pointers(Z51 *r, bool far);
/* --mapper's names: false if `name` is none. */
bool z51_mapper_named(const char *name, Z51Mapper *mapper);

/* The colors images are made in without a palette asked for: the CPC's pens 0-15 and its border
 * as the firmware leaves them, the Gate Array's hardware colors; the TMS9918's colors as
 * sms_set_tms_palette gives the Master System's palettes, 6 bits a color, and gg_set_tms_palette
 * the Game Gear's in 12 bits (0BGR). imgconv makes images in them. */
extern const uint8_t z51_cpc_firmware_inks[17];
extern const uint8_t z51_sms_tms_palette[16];
uint16_t z51_gg_tms_color(int c);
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
    int         mapper;        /* --mapper: a Z51Mapper, -1 none given */
    bool        far_pointers;  /* --pointers far (D-142) */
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
                                  empty /// line ending a paragraph ('\n'), a command's
                                  (`\image`) a line of its own; "" none */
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
/* File i's text as it was read (a command's output: its bytes); `length` its bytes. */
const char *z51_file_text(const Z51 *r, int i, size_t *length);
/* An #include or embed read (D-121), each place once. */
typedef struct Z51Insert {
    int  file, line, col;   /* where it is written (1-based) */
    int  inserted;          /* the file it puts in (its text z51_file_text) */
    bool embed;             /* bytes, not source */
} Z51Insert;
size_t z51_insert_count(const Z51 *r);
const Z51Insert *z51_insert_at(const Z51 *r, size_t i);
/* The first #include or embed that put file i in (a command's output: the one whose commands
 * made it); NULL for the program's file and the modules it imports. */
const Z51Insert *z51_inserted_by(const Z51 *r, int i);
/* Whether file i is a command's output ("input | command"), no file on disk. */
bool z51_file_is_output(const Z51 *r, int i);
/* A command's output's first input, where the runner found it (a file or a folder); NULL for
 * any other file, or an output without one. Its documentation's images are looked for in it
 * (D-123). */
const char *z51_file_input(const Z51 *r, int i);
/* Where *line, *col (1-based) of file i is on disk: for a command's output, the #include or
 * embed whose commands made it (that of an output's output too), the file returned and *line,
 * *col its place; any other file as it is. */
int z51_file_on_disk(const Z51 *r, int i, int *line, int *col);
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
                                  @farret; the SNES's from a bank into the program's code
                                  @near.name); -1 none */
    int far_bank;              /* the bank that is in: -1 none (the SNES's @far.name its
                                  function's) */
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
