/*
 * z51/z51_internal.h - What the files of the compiler share.
 *
 * Each module (the main file and what it imports) is a unit: the
 * preprocessor makes its text (#define / #if; inactive lines blanked,
 * #include'd files in place) with a map from its lines to the files'. A
 * prescan finds the type names; the parser builds the tree of every unit; a
 * check pass resolves names and types, folds constants, lays out structs and
 * rewrites asm blocks; locals get their place in an overlay (functions that
 * are never active together share memory); code generation writes assembly
 * text (each line remembering its source line); passes over that assembly
 * improve it; the assembler (z51_asm.h) makes the program's image.
 *
 * The code is the simple, fixed translation of each construct: bytes in A,
 * words in HL, conditions as flags and jumps, variables at fixed addresses.
 *
 *   z51_util.c         allocation, text, messages
 *   z51_source.c       files and units
 *   z51_preprocess.c   the preprocessor
 *   z51_type.c         the types' table
 *   z51_lex.c          the lexer
 *   z51_parse_*.c      the parser (expressions, statements, declarations)
 *   z51_check_*.c      checking (types, expressions, asm, statements, functions)
 *   z51_gen*.c         code generation (places, expressions, statements, data)
 *   z51_z80_cpu.c, z51_sm83_cpu.c  the Z80 family's CPUs' own forms (D-154)
 *   z51_sm83_lower.c   the SM83's lines from the Z80 family's (D-154)
 *   z51_m6502_*.c      the 6502's code generation (D-129)
 *   z51_w65816_words.c the 65816's: the 6502's byte pairs as words of 16 bits (D-141)
 *   z51_pass*.c        the passes over the assembly, one per file, and assembling
 *   z51_debug.c        debug information
 *   z51_names.c        the program's names, for an editor
 *   z51_output.c       the files: .sna, .bin, .tap
 *   z51_map.c          the map and the memory summary
 *   z51_json.c         the debug information and the names as JSON
 *   z51_optimize.c     B-10's choices
 *   z51.c              the API
 */
#ifndef Z51_Z51_INTERNAL_H
#define Z51_Z51_INTERNAL_H

#include "z51/z51.h"

#include "core/arena.h"

#include <stdarg.h>

enum {
    Z51_MAX_PARAMS = 8,
    Z51_MAX_ERRORS = 100,
    Z51_MAX_IF = 32,
    Z51_MAX_SCOPE = 256,
    Z51_MAX_LOOPS = 32,
    Z51_MAX_INCLUDE = 16
};

/* ================================================================ types */

/* a type is an id into r->types; the first ones are fixed */
enum {
    Z51_T_VOID,
    Z51_T_BYTE,
    Z51_T_WORD,
    Z51_T_BOOL,
    Z51_T_INT /* a number without a type yet */,
    Z51_T_NULL,
    Z51_T_SBYTE,
    Z51_T_SWORD,
    Z51_T_FIX,
    Z51_T_SFIX,
    Z51_T_REAL /* a real number: only while compiling */,
    Z51_T_FIRST
};
enum {
    Z51_TY_SCALAR,
    Z51_TY_ARRAY,
    Z51_TY_STRUCT,
    Z51_TY_PTR,
    Z51_TY_ENUM,
    Z51_TY_BITS,
    Z51_TY_PENDING /* named, not declared yet */,
    Z51_TY_FN /* a function's signature (what *(fn(...)) points to): its parameters' types as
                 fields, its result as elem */
};

typedef struct {
    const char *name;
    int type;
    int off;   /* bytes; a bits field: its first bit */
    int width; /* a bits field: its bits */
    int line, col;
} Z51Field;

typedef struct {
    const char *name;
    int32_t value;
} Z51EnumValue;

typedef struct {
    int kind;
    const char *name; /* struct, enum, bits */
    int size;
    int elem, n; /* array: the element and the count; pointer: what it points to */
    Z51Field *fields;
    int nfields;
    Z51EnumValue *vals;
    int nvals;
    int unit, line, col;
    int layout;            /* struct: 0 not laid out, 1 doing it, 2 done */
    struct Z51Node *count; /* an array's count, until the check (none and n OPEN_COUNT: [], from its
                              first value) */
    struct Z51Node **exprs; /* an enum's values as written, until the check */
    struct Z51Fn *sig; /* TY_FN: the function its calls through a pointer are calls to (no code) */
} Z51TypeInfo;

/* T[]: an array whose count is its first value's */
#define Z51_OPEN_COUNT -2

/* registers, for signatures */
enum {
    Z51_R_NONE,
    Z51_R_A,
    Z51_R_B,
    Z51_R_C,
    Z51_R_D,
    Z51_R_E,
    Z51_R_H,
    Z51_R_L,
    Z51_R_HL,
    Z51_R_DE,
    Z51_R_BC,
    Z51_R_IX,
    Z51_F_CARRY,
    Z51_F_ZERO,
    Z51_R_X, /* the 6502's (D-129) */
    Z51_R_Y,
    Z51_R_AX, /* a word's result on the 6502: A its low byte, X its high */
    Z51_R_AXY, /* a far pointer on the 65816 (D-142): A, X its address, Y its bank */
    Z51_R_COUNT
};

/* around the program's own assembly (asm { }, asm fn): the passes over the assembly leave it as
 * written */
#define Z51_MARK_ASM ";@asm"
#define Z51_MARK_ASM_END ";@end asm"

/* tokens */
enum { Z51_TK_EOF, Z51_TK_NL, Z51_TK_ID, Z51_TK_NUM, Z51_TK_STR, Z51_TK_OP };
enum {
    Z51_OP_EQ = 256,
    Z51_OP_NE,
    Z51_OP_LE,
    Z51_OP_GE,
    Z51_OP_SHL,
    Z51_OP_SHR,
    Z51_OP_ANDAND,
    Z51_OP_OROR,
    Z51_OP_INC,
    Z51_OP_DEC,
    Z51_OP_OPEQ /* x op= y: the op in num */,
    Z51_OP_ARROW /* => */,
    Z51_OP_RANGE /* .. */,
    Z51_OP_PTR /* -> */,
    Z51_OP_UPTO /* ..< */
};

typedef struct Z51Sym Z51Sym;
enum { Z51_LOOP_NONE, Z51_LOOP_COUNTER, Z51_LOOP_VALUE, Z51_LOOP_POINTER, Z51_LOOP_INDEX };
typedef struct Z51Fn Z51Fn;
typedef struct Z51Node Z51Node;
typedef struct Z51Stmt Z51Stmt;

enum {
    Z51_N_NUM,
    Z51_N_NAME,
    Z51_N_UN,
    Z51_N_BIN,
    Z51_N_CALL,
    Z51_N_WIDEN,
    Z51_N_INDEX,
    Z51_N_FIELD,
    Z51_N_DEREF,
    Z51_N_ADDR,
    Z51_N_STR,
    Z51_N_LIT,
    Z51_N_ARRAY,
    Z51_N_CAST,
    Z51_N_DECAY, /* an array as a pointer to its first element */
    Z51_N_IMM,   /* an imm parameter read: its value is in the instruction (sym its var) */
    Z51_N_SLICE, /* for e in p[a..<b]: a the array or pointer, b the first index, args[0] the
                    end, op Z51_OP_RANGE or Z51_OP_UPTO (only there) */
    Z51_N_IN     /* x in [v, a..b] (D-17): a the value, args the items' values or low ends, his
                    their high ends (NULL: a single value) */
};
struct Z51Node {
    int kind, op, type;
    int line, col;
    int32_t value;    /* N_NUM; a fix or an sfix: its 8.8 bits */
    double real;      /* N_NUM of T_REAL */
    const char *name; /* N_NAME, N_CALL, N_FIELD's field */
    Z51Sym *sym;      /* N_NAME: the variable (or constant data); N_CALL: the function */
    int builtin;
    Z51Node *a, *b; /* N_ARRAY of { v } or { i => v }: a the value (D-8) */
    Z51Node **args; /* calls; N_LIT's values; N_ARRAY's elements; N_IN's items */
    Z51Node **his;  /* N_IN: each item's high end, NULL for a value */
    int nargs;
    const char **names; /* N_LIT's fields; N_ARRAY of { i => ... }: the index's name */
    int to;             /* N_LIT / N_CAST: the type written */
    const Z51Field *f;  /* N_FIELD */
    uint8_t *bytes;     /* N_STR: its bytes (a string's characters, an embed's file) */
    int nbytes;
    int *at;            /* N_STR with \{...}: where each of args goes among the bytes, until
                           z51_string_bytes puts their values there */
    const char *label; /* N_STR, constant N_LIT / N_ARRAY: their data */
    bool checked;
    bool constant; /* N_LIT / N_ARRAY: every value known */
    bool cast;     /* N_CALL of a conversion: written as a cast, (byte)x (D-7) */
    bool arrow;    /* N_FIELD through a pointer: p->f (B-3) */
    bool computed;   /* N_ARRAY of { i => ... }: its values computed while compiling (D-8) */
    bool short_list; /* N_ARRAY: fewer values than elements (D-9) */
    Z51Stmt *inl_body;   /* N_CALL of an inline fn: its body for this call (z51_inline_calls) */
    uint32_t inl_bound;  /*   and the parameters put in it as numbers */
};

typedef struct {
    Z51Node **lo, **hi; /* hi NULL: a single value */
    int n;
    Z51Stmt *body;
    int line, col;
} Z51Case;

enum {
    Z51_ST_EXPR,
    Z51_ST_ASSIGN,
    Z51_ST_INC,
    Z51_ST_DEC,
    Z51_ST_SWAP,
    Z51_ST_IF,
    Z51_ST_WHILE,
    Z51_ST_LOOP,
    Z51_ST_DO,
    Z51_ST_BREAK,
    Z51_ST_CONTINUE,
    Z51_ST_RETURN,
    Z51_ST_ASM,
    Z51_ST_VAR,
    Z51_ST_BLOCK,
    Z51_ST_FOR,
    Z51_ST_FORIN,
    Z51_ST_REPEAT,
    Z51_ST_WHEN,
    Z51_ST_FALL /* the last statement of a case in braces (D-5); n 1 when in place */
};
struct Z51Stmt {
    int kind, line, col;
    Z51Node *target, *e; /* assignment, ST_EXPR, return value, var init; for: from; repeat: count;
                            when: value */
    Z51Node *e2, *e3;    /* for: to, step; for in: what it goes through (an array, a pointer,
                            a slice), the elements' count when it is not known (e3) */
    bool down;           /* for ... by below 0 */
    bool upto;           /* for i in a..<b: b not reached (D-1) */
    bool byaddr;         /* for p in &a: each element's address */
    Z51Node **targets, **values;
    int n; /* ST_SWAP */
    Z51Node *cond;         /* if, while, do; for in ... while: the condition to go on */
    int elem;              /* for in: the elements' type */
    int32_t count;         /* for in: their count when known; -1: e3's, or none (while only) */
    Z51Stmt *body, *els;   /* if / loops; els: a block or an if; when: else */
    Z51Stmt *first, *next; /* ST_BLOCK's statements; the next in a block */
    const char *label;     /* a loop's name; break / continue's target */
    const char *text;      /* ST_ASM: the raw text */
    int text_line;
    char **asm_lines; /* ST_ASM after the check: rewritten, one per source line */
    int nasm;
    int end_line;    /* ST_BLOCK: its } */
    Z51Sym *var;     /* ST_VAR; for: the variable; for in: the element */
    Z51Sym *idx;     /* for e, i in */
    Z51Node *by;     /* for in ... by n (D-16): n as written */
    int32_t step;    /* for in: the elements it moves by (D-16; 1 without by; below 0: down) */
    Z51Sym *var2;    /* for in made from a for over two arrays' indexes: the second's pointer */
    Z51Node *e4;     /*   and the second's first element (index_to_pointer) */
    Z51Sym *h1, *h2; /* hidden statics: the end, the count, the pointer */
    int vtype;       /* for i: T */
    Z51Case *cases;
    int ncases;
    bool exhaustive; /* ST_WHEN: its cases take every value (an enum's each, a byte's 0-255) */
};

/* bank N { ... }: the 128K's bank its declarations go to (at C000h) */
typedef struct {
    Z51Node *e;
    int unit, line, col;
    int bank; /* after the check; -1 while unknown or wrong */
} Z51BankDecl;

enum { Z51_S_CONST, Z51_S_VAR, Z51_S_FN };
struct Z51Sym {
    int kind, type;
    const char *name, *label;
    int unit, line, col;
    bool priv; /* _name: its file's only */
    /* constants */
    Z51Node *e; /* also a variable's first value */
    int state;  /* 0 not evaluated, 1 evaluating, 2 done */
    int32_t value;
    bool typed;
    /* variables (and constant data: arrays, strings) */
    bool local, has_init, at, readonly, used;
    bool needed;   /* the code that goes in uses it (a module's globals go in only then) */
    int loop_role; /* a for's own, never written in it: LOOP_COUNTER, LOOP_VALUE, LOOP_POINTER,
                      LOOP_INDEX */
    bool gone;     /* a local whose writes all went (unread_pass): nowhere for the debugger */
    bool nomem;    /* a local no code names after the passes: no place in the locals' area */
    int32_t addr, align;
    Z51Node *at_e, *align_e;
    Z51Fn *owner; /* a local's function */
    int off;      /* a local's place in its function's frame */
    int reg;  /* a local kept in a register (regs_pass): 1 + its RG_ index; 7 BC, 8 DE; 0 in memory
               */
    int live; /* with reg: 1 + its range's number (the code where the register holds it) */
    int scope_end; /* a local: the line of the } that ends where it is seen */
    bool copy;     /* a caller's copy of an inline fn's local */
    bool addressed; /* a variable whose address is taken (&): what it points at may change it */
    bool imm;      /* an imm parameter's: no memory, its label the code's places (D-071) */
    /* functions */
    Z51Fn *f;
    Z51BankDecl *bd; /* in bank N { }: its bank; NULL: the memory always there */
};

typedef struct {
    const char *name;
    int type, reg;
    Z51Sym *var; /* its static copy (none in an asm fn) */
    int line, col;
    Z51Node *def; /* = value: what a call that leaves it out gives (a number the compiler knows) */
    const char *def_text; /* that value as written */
    bool imm;             /* imm: its value written into the instructions that use it (D-071) */
    bool imm_seen;        /* a call was checked */
    bool imm_same;        /* every call gives imm_value: it is in the code, no call writes it */
    int32_t imm_value;
} Z51Param;

typedef struct {
    const char *name;
    int line, col;
} Z51AsmLabel;

struct Z51Fn {
    Z51Sym *s;
    int unit;
    int optimize; /* #optimize's mode + 1 (D-15); 0: the program's */
    Z51Param params[Z51_MAX_PARAMS];
    int nparams;
    int rtype, rreg;
    int keeps; /* reg_mask()s */
    int m6_far; /* the 6502's calls into its bank: 1 the program's, 2 the interrupt's; the
                 * SNES's (D-141): 1 from outside its bank (@far.f, in it), 4 from a bank into the
                 * program's code (@near.f, in bank 0) */
    bool is_asm;
    Z51Stmt *body;
    const char *asm_text;
    int asm_line;
    char **asm_lines;
    int nasm;
    Z51AsmLabel *labels; /* those of its asm { } blocks (or its asm fn body): local to it */
    int nlabels, caplabels;
    Z51Fn **calls;
    int ncalls, capcalls;
    int mark;
    Z51Sym **locals; /* parameters' copies too: the frame */
    int nlocals, caplocals;
    int frame, frame_off; /* the frame's size and its place in the overlay */
    Z51Sym **asm_refs;    /* the globals its asm names */
    int nasm_refs, capasm_refs;
    Z51Fn **asm_calls; /* the functions its asm calls (each in calls too) */
    int nasm_calls, capasm_calls;
    Z51Fn *irq_copy; /* called from the program and from the interrupt: the interrupt's copy (its
                        own locals; the 6502's temporaries) */
    Z51Fn *irq_of;   /* such a copy: the function it copies */
    bool interrupt; /* interrupt fn: IM 2 calls it */
    bool recursive; /* in a cycle of calls (found, B-9): its locals kept on the stack around
                       the calls that can come back */
    bool external;  /* asm fn without a body: a routine of an import asm */
    bool far;       /* called from outside its bank: through @far.name, which pages it in */
    bool has_asm;   /* an asm { } inside (not in an inline fn: its labels would be there twice) */
    bool is_inline; /* inline fn: its body expanded where it is called; no code of its own */
    bool no_code;   /* its body makes no code (z51_find_no_code): a call makes only what its
                       arguments do, and is no call (the function has code only when its address
                       is taken or asm calls it) */
    bool is_sig; /* a signature's: what a call through a *(fn(...)) calls; "calls" every function of
                    that signature whose address is taken (the frames, the reach); no code */
    int sig_type;   /* its TY_FN (a signature's; a function's whose address is taken) */
    bool addressed; /* its address is taken (a value of a *(fn(...))) */
    int addr_unit, addr_line, addr_col; /* where, first */
    Z51Sym **inl_of,
        **inl_as; /* a function that expands inline fns: their locals, and its own copies of them */
    int ninl, capinl;
    struct Z51Node **inl_calls; /* its calls to inline fns, as written in it */
    int ninl_calls, capinl_calls;
    int reach; /* 1 from main, 2 from the interrupt (3 both) */
    bool imm_fn; /* has imm parameters, or had them (the program weighed without imm) */
};

/* ================================================================ the compiler */

typedef struct {
    char *path;
    char *text; /* as read */
    size_t len;
    size_t *line_at;
    int nlines;
    uint8_t *inactive; /* per line: left out by #if, #else... (first reading); NULL before */
    bool output;       /* a command's output (z51_command_output), no file on disk */
    char *input;       /* an output's: where its first input was found (the runner's), or NULL */
} Z51SourceFile;

typedef struct {
    int file, line;
    int copy; /* an inline fn's expansion, an #include: which (Z51Line.copy) */
} Z51SourcePos;


/* D-11: the diagnostics #allow turns off, by name (z51_util.c's table: name, error or warning) */
typedef enum {
    Z51_D_UNINIT,       /* a local read before it is written (D-10): an error */
    Z51_D_SHORT_LIST,   /* fewer values than elements (D-9) */
    Z51_D_LOCAL_INIT,   /* a local array's or struct's value, copied on every call (D-12) */
    Z51_D_LITERAL_COPY, /* an array's or struct's literal assigned, copied each time (D-130) */
    Z51_D_WIDEN,        /* a byte widened to a word, not written */
    Z51_D_MISSING_CASE, /* an enum's when without every value nor else (B-7) */
    Z51_D_NEVER_RUNS,   /* a for whose end is not above its start */
    Z51_D_IMM_SLOWER,   /* an imm parameter that costs more than it saves (D-071) */
    Z51_D_IMM_UNREAD,   /* an imm parameter no instruction carries */
    Z51_D_CONTENDED,    /* imm code in contended memory */
    Z51_D_REDEFINE,     /* a #define given again */
    Z51_D_COUNT
} Z51Diag;

typedef struct {
    int file, line;      /* the line it turns diagnostics off on: the one after #allow */
    int col;             /* #allow's, for the warning when it turns nothing off */
    unsigned mask, used; /* 1 << Z51Diag */
} Z51Allow;

typedef struct {
    int unit, line, col; /* where its condition is (its unit's line) */
    char *text;          /* the condition as written */
} Z51AssertAt;

typedef struct {
    int unit, line, col; /* the function's line: the one after #optimize's (its unit's) */
    int mode;            /* Z51Optimize */
} Z51OptimizeAt;

typedef struct {
    int file; /* its .z51 */
    char *pp; /* its text after the preprocessor, #include'd files in place */
    size_t len, cap;
    Z51SourcePos *map; /* its lines (1-based): file and line */
    int nmap, capmap;
    int *imports;
    int nimports, capimports;
} Z51Unit;

typedef struct {
    const char *name;
    bool has_value;
    int32_t value;
    int unit, from, to; /* lines [from, to) of a unit; unit -1: everywhere */
} Z51Define;

typedef struct {
    const char *name;
    int unit, line, col;
    bool priv;
    int type;
    bool alias, resolving;
    size_t pos; /* an alias: where its type is written */
    int pos_line;
} Z51TypeName;

typedef struct {
    const char *src;
    size_t pos, len;
    int line;
    size_t bol;
} Z51LexState;

typedef struct {
    int kind, op;
    int32_t num;
    double real; /* a number with a point (n == -2) */
    const char *s;
    int n;
    int line, col;
    bool nl; /* a line break before it */
} Z51Token;

typedef struct {
    const char *name;
    const char *brk, *cont;
} Z51LoopContext;

/* An imm parameter's place in an instruction (z51_imm_expand), checked once assembled */
typedef struct {
    const char *at;   /* the instruction's label */
    const char *what; /* "fill's count" */
    Z51SourcePos pos; /* where it is written */
    uint8_t size;     /* the parameter's bytes */
    bool disp;        /* (ix+d)'s d */
} Z51ImmSlot;

/* A piece of the program the layout places (z51_pieces.c, D-152) */
typedef enum Z51PieceKind {
    Z51_PIECE_CODE,
    Z51_PIECE_DATA,   /* bytes in the program: constants, variables with their values */
    Z51_PIECE_VARS,   /* room only: with the code in the ROM, the variables in the RAM */
    Z51_PIECE_LOCALS,
    Z51_PIECE_KINDS
} Z51PieceKind;
typedef struct Z51Piece {
    Z51PieceKind kind;
    int32_t align;             /* its start a multiple of it (1: any) */
    int32_t from;              /* the lowest address it may start at (0: any; the NES's DMC) */
    bool holes;                /* it may go in a hole (the memory always there's, never written
                                * in a ROM) */
    int bank;                  /* -1: the memory always there */
    int region;
    int hole;                  /* the hole it is in (-1 none) */
    bool present;              /* its labels assembled */
    int32_t at, in, end;       /* its start (before its padding), its bytes' start and end */
} Z51Piece;

/* What z51_place orders: a size, an alignment (1: any), the lowest address (0: any) */
typedef struct Z51PlaceItem {
    int32_t size, align, from;
} Z51PlaceItem;
typedef struct Z51Window {   /* addresses kept out of (the banks' window) */
    int32_t start, end;
} Z51Window;

/* The pieces of a place (the memory always there, or a bank), for the memory's summary */
typedef struct Z51PieceTotals {
    int32_t bytes[Z51_PIECE_KINDS];   /* by kind, each with its padding (not the banks' window) */
    int32_t in_holes[Z51_PIECE_KINDS];   /* by kind, those in the holes */
    int32_t holes_empty;              /* the holes' bytes left empty */
    bool locals_in_hole;
} Z51PieceTotals;

struct Z51 {
    Z51AsmReader reader;
    void *reader_user;
    Z51Runner runner; /* z51_set_runner; NULL: none */
    void *runner_user;
    uint16_t org;
    bool module_allowed; /* z51_allow_module */
    CoreArena arena;
    Z51ImmSlot *imm_slots; /* the imm parameters' places (D-071) */
    int nimm_slots, capimm_slots;
    bool imm_plain; /* imm left out of Z51 functions (not asm fns): the program they are weighed
                       against (z51_imm_weigh) */
    char **paths;
    int npaths, cappaths;
    int nlibrary;   /* the last of them the library's (z51_add_library) */

    Z51SourceFile *files;
    int nfiles, capfiles;
    Z51Insert *inserts; /* z51_note_insert */
    int ninserts, capinserts;
    Z51Unit *units;
    int nunits, capunits;
    Z51Message *msgs;
    int nmsgs, capmsgs, nerrors;
    Z51Allow *allows; /* D-11 */
    int nallows, capallows;
    Z51OptimizeAt *optimizes; /* D-15: #optimize, for the function on the line after */
    int noptimizes, capoptimizes;
    Z51AssertAt *asserts; /* D-18: #assert, checked once the program's names are known */
    int nasserts, capasserts;
    Z51Define *defs;
    int ndefs, capdefs;

    Z51TypeInfo **types;
    int ntypes, captypes;
    Z51TypeName *tnames;
    int ntnames, captnames;

    Z51Sym **syms; /* globals, of every unit */
    int nsyms, capsyms;
    Z51Fn **fns;
    int nfns, capfns;
    Z51Sym **datas; /* constant data: strings, literals */
    int ndatas, capdatas;
    bool rom; /* import "rom": IY and IM 1 are the ROM's */
    Z51SourcePos rom_line;
    char **asm_files; /* import asm: their paths */
    int nasm_files;
    Z51Fn *interrupt;
    int optimize;      /* Z51Optimize (z51_set_optimize) */
    const Z51Profile *profile;   /* z51_set_machine */
    bool org_set;      /* z51_set_org was called: else the profile's */
    bool in_rom;       /* the code in the ROM, the variables in the RAM (z51_set_code) */
    bool code_set;     /* z51_set_code was called: else the profile's in_rom */
    bool mapper_elsewhere;   /* z51_set_mapper on a machine other than the NES */
    bool far_ptrs;           /* data pointers of 3 bytes: the address and its bank (D-142) */
    bool far_elsewhere;      /* z51_set_far_pointers on a machine other than the SNES */
    bool ram_init;     /* the code in the ROM: the start-up copies values to the RAM (@init) */
    char name[17];     /* the program's name (z51_set_name): its files' on a tape or a disk */
    Z51BankDecl **bds; /* every bank { } */
    int nbds, capbds;
    Z51BankDecl *cur_bd; /* parsing inside one */
    bool banks;          /* the program has things in banks */
    int ctx_bank;        /* checking: the bank of the code or data being checked (-1 none) */
    int told_unit, told_line, told_col; /* z51_bank_reaches's last error (said once) */
    int far_args; /* making a call to another bank's function: its literals go where every bank sees
                     them */
    int bank_from[Z51_BANK_COUNT], bank_to[Z51_BANK_COUNT]; /* the lines of out of each bank's
                                                               part (for its messages) */
    int narounds;                 /* the parts placed round the banks' window (AROUND) */

    /* parsing (and messages: the unit they are in) */
    int unit;
    Z51LexState lx;
    const char *stmt_at; /* where the statement being parsed starts (z51_skip_line) */
    Z51Token tok;
    bool quiet;     /* the prescan: no messages */
    Z51Fn *parsing; /* the function whose body is being read (its asm labels) */

    /* checking */
    Z51Fn *cur;
    Z51Sym *scope[Z51_MAX_SCOPE];
    int nscope;
    const char *loop_names[Z51_MAX_LOOPS];
    int nloop_names;
    bool slice_ok; /* parsing a for in's source: p[a..<b] is a slice */
    int nhidden;
    int blk_end; /* the } of the block being checked (where a local is seen) */
    Z51Fn *inl;  /* the inline fn being expanded (its return: to inl_end) */
    const char *inl_end;
    int inl_copy;         /* ... its copy's number (Z51Line.copy) */
    const char *icall;    /* a call through a pointer being made: the label of its CALL (its address
                             goes there); with the code in the ROM, of its JP in the RAM */
    const char **ram_jumps; /* with the code in the ROM: each call through a pointer's JP, in the
                               RAM (its address written there; C3h copied by the start-up) */
    int nram_jumps, capram_jumps;
    int pp_copy, ncopies; /* the #include being read: its copy's number; how many so far */
    Z51Symbol *dsyms;     /* z51_analyze_file: the program's names */
    int ndsyms, capdsyms;

    /* code */
    char *out;
    size_t outlen, outcap;
    Z51SourcePos *map; /* per line of out */
    int nmap, capmap;
    Z51SourcePos at;
    Z51SourcePos last_comment;
    int nlabels;
    Z51LoopContext loops[Z51_MAX_LOOPS];
    int nloops;
    bool use_mul8, use_div8, use_mul16, use_div16, use_div8s, use_div16s, use_mulfix, use_mulsfix,
        use_divfix, use_divsfix, use_sincos, use_sqrtfix;
    bool use_halt; /* halt() called through @halt (the ZX81's: its tail has it only then) */
    /* the 6502's (D-129): the temporaries an expression has taken, those a statement starts
     * with (an inline fn's body's: its caller's expression's), the most each context took (the
     * program's @t, the interrupt's @it); runtime routines */
    int m6_tmp, m6_tmp_base, m6_tmax[2];
    /* the locals in the fast page: the 6502's zero page, the SM83's HRAM (z51_fast_locals) */
    bool fast_locals;
    bool m6_use_copy, m6_use_fill, m6_use_mul8w, m6_use_icall;
    unsigned m6_irt; /* the 65816's: the runtime's routines the interrupt's code has copies of */
    unsigned m6_brt[Z51_BANK_COUNT]; /* the SNES's: those each bank's code has copies of (@bN;
                                      * the interrupt's code there the 6502's, @bNi) */
    unsigned m6_birt[Z51_BANK_COUNT];
    bool m6_near_icall, m6_near_halt; /* the SNES's: calls through a pointer, halt()s in banks */
    bool words_made; /* the 65816's: z51_w65816_relax made the words of 16 bits */
    int m6_fa[2]; /* the bytes of @fa and @ifa, the calls into a bank's (the program's, the
                   * interrupt's) */
    int overlay; /* the locals' area */
    /* the interrupt's table at the start (org from 8000h): where it and its jump go, and the holes
     * round them, filled with pieces (place_holes, D-152) */
    int32_t im2_table, im2_jp; /* (im2_jp: where the interrupt fn goes) */
    /* the layout's (z51_pieces.c, D-152): the pieces, their regions, the holes */
    Z51Piece *pieces;
    int npieces, cappieces;
    int piece_open;            /* the piece being written (-1 none) */
    int nregions;
    bool region_open;          /* the last line written was a piece's end, or a comment after */
    int32_t *holes;            /* each hole's bytes */
    int nholes, capholes;
    bool placed;               /* the layout done: jumps between pieces may be made short */

    Z51Asm *as;
    Z51Line *lines;
    int nlines, caplines;
    int nlive; /* registers' ranges (regs_pass), marked ;@live n / ;@end live n */
    uint16_t *live_lo, *live_hi;

    /* debugging */
    Z51DebugType *dtypes;
    int ndtypes, capdtypes;
    int *dmap; /* a type's index in dtypes, -1 none yet */
    Z51DebugVar *dglobals;
    int ndglobals, capdglobals;
    Z51DebugFunc *dfuncs;
    int ndfuncs;
    Z51LineCost *costs; /* each source line's T-states (z51_line_costs) */
    int ncosts, capcosts;
};

/* the built-in functions (a call's builtin) */
enum {
    Z51_B_NONE,
    Z51_B_BYTE,
    Z51_B_WORD,
    Z51_B_WORD2 /* word(h, l) */,
    Z51_B_HI,
    Z51_B_LO,
    Z51_B_PEEK,
    Z51_B_PEEKW,
    Z51_B_POKE,
    Z51_B_POKEW,
    Z51_B_IN,
    Z51_B_OUT,
    Z51_B_HALT,
    Z51_B_DI,
    Z51_B_EI,
    Z51_B_ROL,
    Z51_B_ROR,
    Z51_B_SWAP,
    Z51_B_COPY,
    Z51_B_FILL,
    Z51_B_CLEAR,
    Z51_B_LEN,
    Z51_B_SIZEOF,
    Z51_B_OFFSET,
    Z51_B_SBYTE,
    Z51_B_SWORD,
    Z51_B_FIX,
    Z51_B_SFIX,
    Z51_B_INT,
    Z51_B_FRAC,
    Z51_B_MIN,
    Z51_B_MAX, /* (at run time: not in the table, the compiler's own functions first) */
    Z51_B_ABS,
    Z51_B_SIN,
    Z51_B_COS,
    Z51_B_SQRT
};

enum { Z51_HV_A, Z51_HV_HL, Z51_HV_DE, Z51_HV_BC, Z51_HV_N }; /* the registers insn_changes tells */

/* ---- The passes over the assembly ---- */

/* the registers a local can live in (regs_pass) */
typedef struct {
    char **text;
    Z51SourcePos *map;
    int n;
    Z51 *r;         /* the program the lines are of (what calls and RETs need) */
} Z51Lines;

typedef struct {
    const char *name; /* its label */
    int from, to;     /* its lines [from, to) */
    int own;          /* the registers its own code touches */
    int clob;         /* with what it calls */
    Z51Fn *f;
} Z51Routine;

typedef struct {
    Z51Routine *rs;
    int n;
    int **calls;
    int *ncalls;
} Z51Routines;

typedef struct {
    int line; /* LD HL,(p) or LD (p),HL */
    bool store;
    bool ok;  /* an access made (IX+d) */
    int gain; /* T-states it saves (or loses, below 0), not weighed */
    int end;  /* the access's last line */
} Z51IxUse;

enum {
    Z51_RG_B = 1,
    Z51_RG_C = 2,
    Z51_RG_D = 4,
    Z51_RG_E = 8,
    Z51_RG_IXH = 16,
    Z51_RG_IXL = 32,
    Z51_RG_H = 64,
    Z51_RG_L = 128,
    Z51_RG_ALL = 255,
    Z51_RG_N = 8
};

extern const char *const z51_rg_names[Z51_RG_N];
/* The Z51_RG_* registers a register's name (any of z80isa's, a pair both halves) is; 0: none of
 * them (A, SP, IY..., or no register) */
int z51_rg_of_name(const char *name, size_t length);
/* Whether `name` is one of z51_rg_names' byte registers (B C D E IXH IXL H L): its index, or -1 */
int z51_byte_reg(const char *name);
/* Whether `name` is one of z51_rg_names' byte registers (B C D E IXH IXL H L): its index, or -1 */
int z51_byte_reg(const char *name);

/* z51_optimize.c: B-10's choices */
typedef enum Z51CopyWay { Z51_COPY_THROUGH_A, Z51_COPY_LDI, Z51_COPY_LDIR } Z51CopyWay;
Z51CopyWay z51_copy_way(const Z51 *r, int n, Z51CopyWay balanced);
/* a byte divided by the number d (not a power of two) as (x * m) >> s, every x right; m up to 9
 * bits (past 255: (((x * (m - 256)) >> 8) + x) >> (s - 8), the sum's ninth bit through the carry):
 * true and m, s when the mode takes it (not size: a call is smaller) */
bool z51_div8_reciprocal(const Z51 *r, int d, int *m, int *s);
/* #optimize MODE (D-15) at a unit's line: kept for the function on the next one */
bool z51_optimize_directive(Z51 *r, int unit, int line, int col, const char *rest);
/* each #optimize given to its function (an error where none is on the next line) */
void z51_optimize_place(Z51 *r);
/* f's mode: its #optimize's, or the program's */
int z51_fn_optimize(const Z51 *r, const Z51Fn *f);
/* the same whatever the mode */
bool z51_div8_reciprocal_any(int d, int *m, int *s);
/* a signed byte divided by a number from 1 inline (|x| divided, the sign put back): not in size */
bool z51_signed_div_inline(const Z51 *r);
void z51_emit_copy(Z51 *r, int n, Z51CopyWay way);
bool z51_when_by_table(const Z51 *r, int values, int ranges, int32_t covered, int32_t span);
int z51_repeat_unroll(const Z51 *r, const Z51Stmt *s);
void z51_inline_once_called(Z51 *r);
void z51_find_no_code(Z51 *r);

/* ---- Shared functions ---- */

extern const char *const z51_reg_names[];
int z51_reg_mask(int r);
/* k where v is 2 to the k; -1 when it is no power of 2 */
int z51_log2_exact(int32_t v);
bool z51_reg_is_byte(int r);
bool z51_reg_is_word(int r);

/* z51_check_asm.c */
const Z51AsmLabel *z51_fn_label(const Z51Fn *f, const char *name);
void z51_rewrite_asm(Z51 *r, const char *text, int line, char ***lines, int *n);

/* z51_check_expr.c */
Z51Sym *z51_lookup(Z51 *r, const char *name);
Z51Node *z51_copy_node(Z51 *r, const Z51Node *e);
bool z51_fold_known(Z51 *r, Z51Node *e);
/* x op y of whole numbers, as the language computes it (the preprocessor's too); false: a
 * division by zero */
bool z51_int_op(int op, int64_t x, int64_t y, int64_t *v);
/* a binary operator's level, 3 (* / %) to Z51_LEVELS (||): the lower binds tighter; 0 not one */
enum { Z51_LEVELS = 11 };
int z51_binary_level(int op);
/* tokens read from `text` (`n` bytes, its line `line`) instead of the unit's: what was read is
 * given back by z51_lex_text_end */
Z51LexState z51_lex_text(Z51 *r, const char *text, size_t n, int line);
void z51_lex_text_end(Z51 *r, Z51LexState saved);
/* v as a number of type t: an sbyte's, an sword's or an sfix's by its sign */
int32_t z51_signed_value(int32_t v, int t);
/* an inline fn's body for a call: its parameters whose arguments are numbers put in it as such
 * and what they make known folded (an if, a when taking one way), each one's bit in *bound (no
 * argument stored for it); the body itself when none is */
Z51Stmt *z51_inline_body(Z51 *r, const Z51Fn *f, Z51Node *const *args, uint32_t *bound);
/* a body copied for the interrupt: the locals from[i] made to[i], each call to a function with
 * an interrupt copy (irq_copy) made to the copy */
Z51Stmt *z51_interrupt_body(Z51 *r, const Z51Stmt *body, Z51Sym *const *from, Z51Sym *const *to,
                             int n);
/* each call of an inline fn its body (inl_body), and each function the calls those bodies make
 * (what a way not taken calls is not called) */
void z51_inline_calls(Z51 *r);
bool z51_is_place(const Z51 *r, const Z51Node *e);
/* A string's \{...} constants put among its bytes (a byte each, a word two); false: one is
 * not a constant byte or word (told). */
bool z51_string_bytes(Z51 *r, Z51Node *e);
bool z51_is_bitfield(const Z51 *r, const Z51Node *e);
bool z51_coerce(Z51 *r, Z51Node *e, int want, const char *what);
bool z51_is_compare(int op);
bool z51_check_to(Z51 *r, Z51Node *e, int want, const char *what);
void z51_check_uninit(Z51 *r, Z51Fn *f);
void z51_add_call(Z51Fn *from, Z51Fn *to);
void z51_add_asm_call(Z51Fn *from, Z51Fn *to); /* (from asm: no call node to make another) */
bool z51_bank_visible(Z51 *r, const Z51Sym *s, int line, int col);
void z51_far_args(Z51 *r, Z51Node *e, const Z51Fn *f, bool addr);
/* Whether a call to f from the code of bank `from` (-1 none) leaves that code's bank: into
 * another bank; with banks apart (the SNES's) out of a bank too (D-141) */
bool z51_far_call(const Z51 *r, const Z51Fn *f, int from);
/* On the SNES (D-141), whether e (a name, its fields and elements) is one of the program's
 * constants (bank 0's) read by the code of a bank: by long addressing */
bool z51_bank0_const(const Z51 *r, const Z51Node *e);
/* Whether the code being made may take e's address: not a bank 0's constant's in a SNES's bank
 * (its pointers are its own bank's); false after its error */
bool z51_bank_reaches(Z51 *r, const Z51Node *e);
/* Far pointers' banks (D-142): the code's (0 for bank 0's), a number's (from 8000h the code's,
 * else 0: the RAM and the registers are in every bank), a fixed place's (a bank's constant its
 * bank, the rest 0), a literal's by its label */
int z51_code_bank(const Z51 *r);
int z51_number_bank(const Z51 *r, int32_t v);
int z51_place_bank(Z51 *r, Z51Node *e);
int z51_data_bank(const Z51 *r, const char *label);
Z51Fn *z51_sig_fn(Z51 *r, int sig, int line, int col);
bool z51_check_expr(Z51 *r, Z51Node *e);
int32_t z51_const_value(Z51 *r, Z51Sym *s, bool *ok);

/* z51_check_fn.c */
void z51_place_params(Z51 *r, Z51Fn *f);

/* ---- imm parameters (D-071, z51_pass_imm.c) ---- */
/* The name an imm parameter's uses carry in the code until z51_imm_expand: f.@imm.p */
const char *z51_imm_token(Z51 *r, const Z51Fn *f, const Z51Param *p);
/* That name for a read of one (a Z51_N_IMM) */
const char *z51_imm_read(Z51 *r, const Z51Node *e);
/* f's imm parameter called `name`, or NULL */
const Z51Param *z51_imm_param(const Z51Fn *f, const char *name);
bool z51_has_imm(const Z51Fn *f);
/* What a function with imm parameters cannot be (recursive, called through a pointer, in a
 * bank) */
void z51_imm_check(Z51 *r);
/* Before assembling: each use made a place (a label before its instruction, the value's address
 * after), each call's store one store per place */
void z51_imm_expand(Z51 *r);
/* Once assembled: each place an instruction's immediate value or (ix+d)'s d of the size */
void z51_imm_verify(Z51 *r);
/* z51_imm_cost.c: the program compiled again without imm in its Z51 functions, each one's code
 * and calls compared: a warning when imm is slower, else what it costs a call and saves a loop
 * turn (information) */
void z51_imm_weigh(Z51 *r, int file);
bool z51_init_ok(Z51 *r, const Z51Node *e);
void z51_check_program(Z51 *r);
/* #assert condition (D-18): kept, its text, to check with the program's names */
void z51_assert_directive(Z51 *r, int unit, int line, int col, const char *text);
/* each #assert's condition: a value the compiler knows, not 0 (else an error at it) */
void z51_check_asserts(Z51 *r);

/* z51_check_stmt.c */
bool z51_ends_flow(const Z51Stmt *s);
bool z51_must_return(const Z51Stmt *s);
void z51_add_local(Z51 *r, Z51Sym *v);
void z51_check_labels(Z51 *r, Z51Fn *f);
int z51_type_from_value(Z51 *r, const Z51Sym *v, const Z51Node *e);
bool z51_no_agg_copy(Z51 *r, const Z51Node *e, int type);
void z51_check_block(Z51 *r, Z51Stmt *b);

/* z51_check_type.c */
bool z51_reserved_by_asm(const char *s);
const char *z51_global_label(Z51 *r, const Z51Sym *s);
void z51_layout(Z51 *r, int t);

/* z51.c: the program whose main file is `file` compiled */
bool z51_compile_unit(Z51 *r, int file);

/* z51_debug.c */
void z51_build_debug(Z51 *r);
/* A line of the assembly that is data (db, dw, ds...): no instructions to decode */
bool z51_is_data_line(const char *text);
/* The bytes an assembled line made (in its bank's memory when it has one) */
const uint8_t *z51_line_code(const Z51 *r, const Z51AsmLine *l);

/* z51_gen.c */
void z51_out_line(Z51 *r, const char *s);
void z51_emit(Z51 *r, const char *fmt, ...) CORE_PRINTF_FMT(2, 3);
void z51_label(Z51 *r, const char *l);
const char *z51_new_label(Z51 *r);
void z51_at_line(Z51 *r, int line);
bool z51_fixed(Z51 *r, Z51Node *e, const char **base, int32_t *off);
const char *z51_fn_entry(Z51 *r, const Z51Fn *f);
/* the 6502's registers of a call through a pointer (words in AX first, bytes in A, X, Y); false
 * when they do not fit */
bool z51_m6_sig_regs(const Z51 *r, const Z51Param *ps, int n, int *regs);
bool z51_m6_via(const Z51 *r, const Z51Fn *f); /* whether f has a .@via entry */
const char *z51_addr_text(Z51 *r, const char *base, int32_t off);
bool z51_is_simple(Z51 *r, Z51Node *e);
const char *z51_ref(Z51 *r, Z51Node *e);
void z51_add_hl(Z51 *r, int32_t k);
void z51_gen_addr(Z51 *r, Z51Node *e);
bool z51_addr_cheap(Z51 *r, Z51Node *e, bool *de);
void z51_load_byte(Z51 *r, Z51Node *e);
void z51_load_word(Z51 *r, Z51Node *e);
bool z51_is_place_kind(const Z51Node *e);
bool z51_bits_in_byte(Z51 *r, Z51Node *e, int *off);
void z51_gen_bits_field(Z51 *r, Z51Node *e);

/* z51_gen_data.c */
const char *z51_data_label(Z51 *r, Z51Node *e);
void z51_gen_program(Z51 *r);

/* A machine's start-up (z51_startup.c), by Z51Family */
/* The start-up's lines round the machine's: the interrupts held, given back (NULL: they stay
 * held), main called, the stop */
typedef struct Z51StartLines {
    const char *hold, *give, *call, *stop;
} Z51StartLines;

typedef struct Z51Startup {
    void (*device)(Z51 *r);
    bool im2;                  /* the interrupt fn through IM 2's table, placed first if it can */
    void (*load)(Z51 *r);      /* at @start, before its DI */
    void (*start)(Z51 *r);     /* after @start's DI */
    void (*loads)(Z51 *r);     /* after @stop: what `load` reads */
    void (*tail)(Z51 *r);      /* after the data */
    void (*vars)(Z51 *r);      /* its variables, in the data's place */
    void (*vectors)(Z51 *r);   /* the code in the ROM: the vectors under org, after the code */
    const char *tail_name;     /* what the tail is, in the memory's summary */
    const Z51StartLines *lines;   /* NULL: the CPU's */
} Z51Startup;
/* z51_pieces.c (D-152): the program's pieces (a function, a runtime routine, a datum, the
 * locals' area), each written between z51_piece_begin and z51_piece_end, placed once their sizes
 * are known: in the holes the program leaves at fixed places (z51_hole) and, in each region (the
 * pieces written one after another), the aligned first with the others in the gaps they leave */
int z51_piece_begin(Z51 *r, Z51PieceKind kind, int32_t align, int32_t from, bool holes, int bank);
void z51_piece_end(Z51 *r, int n);
void z51_hole(Z51 *r, int32_t size);
void z51_piece_line(Z51 *r, const char *line);   /* (z51_out_line's: where regions end) */
/* the pieces placed, from the last assembly; whether their order changed */
bool z51_place_pieces(Z51 *r);
void z51_piece_measure(Z51 *r);   /* each piece's place, from the last assembly */
/* a piece's start or end (@piece.N...:): jumps are not threaded past it (what follows moves) */
bool z51_piece_marker(const char *line);
/* the order of the items not `done` from address a (each marked done): the constrained first,
 * the most first, the others in the gaps they leave, the largest that fit first, the rest in
 * their order; kept out of w if any. The items placed, in out; their count */
int z51_place(const Z51PlaceItem *it, int n, bool *done, int32_t a, const Z51Window *w,
              int *out);
/* the items not done that fill a hole of `size` bytes at `at`, the largest that fit first */
int z51_place_hole(const Z51PlaceItem *it, int n, bool *done, int32_t at, int32_t size,
                   int *out);
void z51_piece_totals(const Z51 *r, int bank, Z51PieceTotals *t);
const Z51Startup *z51_startup(const Z51 *r);

/* z51_gen_expr.c */
void z51_gen_value(Z51 *r, Z51Node *e);
void z51_word_mul_const(Z51 *r, int32_t k);
void z51_gen_byte(Z51 *r, Z51Node *e);
void z51_gen_word(Z51 *r, Z51Node *e);
void z51_gen_cond(Z51 *r, Z51Node *e, const char *to, bool when);
void z51_gen_bool(Z51 *r, Z51Node *e);
/* the functions' frames in the locals' area (r->overlay), their locals' offsets */
void z51_place_frames(Z51 *r);
/* after the passes: locals no code names lose their place, the frames placed again */
void z51_locals_pass(Z51 *r);
/* the bool e in the flag a function returns it in (true: the carry, or zero): true when done;
 * false when it jumps to `yes` when true and falls through when false, no flag set */
bool z51_gen_flag_result(Z51 *r, Z51Node *e, bool carry, const char *yes);
/* the value in A (a byte) or HL (a word, kept) matched with values and ranges (a when's case,
 * x in [...]): a jump to `to` when one holds, on otherwise */
void z51_gen_match(Z51 *r, Z51Node **lo, Z51Node **hi, int n, bool word, const char *to);
/* what a when or an in goes on: a byte, a word or an enum (else an error at e) */
bool z51_case_type_ok(Z51 *r, const Z51Node *e, const char *what);
/* a case's value or range lo..hi checked as type t: numbers the compiler knows, lo <= hi */
bool z51_check_case_item(Z51 *r, Z51Node *lo, Z51Node *hi, int t);
void z51_gen_call(Z51 *r, Z51Node *e);
/* Whether call `e` to an inline fn hands its arguments on (its parameters get no copies). */
bool z51_hands_on(const Z51Node *e);
bool z51_same_place(const Z51Node *a, const Z51Node *b);
bool z51_gen_swap2(Z51 *r, const Z51Stmt *s);
Z51Node *z51_synth(Z51 *r, int kind, Z51Node *a, int type);
Z51Node *z51_num(Z51 *r, int32_t v, int type);
void z51_spread_first(Z51 *r, Z51Node *a);
Z51Node *z51_element(Z51 *r, Z51Node *a, int i);
void z51_gen_builtin(Z51 *r, Z51Node *e);

/* z51_z80_cpu.c, z51_sm83_cpu.c (D-154): what the Z80 family's CPUs do otherwise, which the
 * shared generator asks for (it never names one) */
typedef struct Z51Z80Family {
    int nkeeps;                  /* the registers an interrupt keeps: BC, DE, HL (IX the Z80's) */
    bool ix;                     /* IX and IY: the IX pass, locals in IXH and IXL */
    bool djnz;                   /* DJNZ: DEC B and JP NZ made one once assembled */
    const char *reti;            /* an interrupt's return, after its POP AF */
    void (*abs_a)(Z51 *r);       /* A without its sign */
    void (*signed_less)(Z51 *r); /* the carry: A < B, both signed (B may change) */
    /* a call into a bank (z51_gen_data.c's gen_far, gen_farret), every register kept both
     * ways: before its paging the bank paged in now left on the stack under the caller's AF,
     * A free (far_keep); after it AF back (far_back); back from the bank, the one left on the
     * stack in A (ret_take), and after its paging the registers back, the stack's word dropped
     * and RET (ret_back) */
    const char *far_keep, *far_back, *ret_take, *ret_back;
} Z51Z80Family;
extern const Z51Z80Family z51_z80_own, z51_sm83_own;
static inline const Z51Z80Family *z51_z80_family(const Z51 *r)
{
    return r->profile->cpu == Z51_CPU_SM83 ? &z51_sm83_own : &z51_z80_own;
}

/* Whether the program's code is the 6502's generator's: the 6502's, the 65816's (D-141); else
 * the Z80 family's (the Z80's, the SM83's: D-154). */
static inline bool z51_m6(const Z51 *r)
{
    return r->profile->cpu == Z51_CPU_6502 || r->profile->cpu == Z51_CPU_65816;
}

/* The SM83's locals in HRAM (D-154): from FF8Ah (under it the start-up's OAM DMA routine at
 * FF80h-FF87h and lib/gb's two bytes) to FFFEh (FFFFh is IE), reached by LDH */
enum { Z51_SM83_HRAM_LOCALS = 0xFF8A, Z51_SM83_HRAM_END = 0xFFFF };

/* z51_m6502_expr.c, z51_m6502_stmt.c: the 6502's code (D-129). A byte in A; a word into a
 * place of two bytes (its low byte first), or A and X (a function's result). */
typedef enum Z51M6Kind {
    Z51_M6_IMM,  /* #n, #<label */
    Z51_M6_MEM,  /* an address: zero page or absolute */
    Z51_M6_MEMX, /* an address plus X */
    Z51_M6_PTR   /* (pointer),y: the pointer in the zero page, Y the offset */
} Z51M6Kind;
typedef struct Z51M6Op {
    Z51M6Kind kind;
    const char *base;  /* IMM: a label (its address) or NULL; MEM, MEMX: the address's text; PTR:
                          the pointer's */
    int32_t value;     /* IMM: the number, or added to the label; MEM, MEMX: added; PTR: Y */
    bool narrow;       /* a byte read as a word: its high byte 0 */
    const char *x;     /* MEMX: what X is loaded with first (an operand's text); NULL: set */
    bool far;          /* MEM, MEMX: read by long addressing (`f:`: bank 0's constants from a
                          SNES's bank, D-141) */
    const char *xw;    /* MEMX on the 65816: X of 16 bits loaded with this word (an operand's
                          text) at each use, 8 bits again after it; NULL: none */
} Z51M6Op;
Z51M6Op z51_m6_temp(Z51 *r, int n);
void z51_m6_free(Z51 *r, int n);
const char *z51_m6_text(Z51 *r, const Z51M6Op *o, int k);
void z51_m6_use(Z51 *r, const char *mn, const Z51M6Op *o, int k);
bool z51_m6_has_call(const Z51Node *e);
bool z51_m6_operand(Z51 *r, Z51Node *e, Z51M6Op *o);
void z51_m6_place(Z51 *r, Z51Node *e, Z51M6Op *o, bool keep_a);
void z51_m6_byte(Z51 *r, Z51Node *e);
void z51_m6_bool(Z51 *r, Z51Node *e);
void z51_m6_word_to(Z51 *r, Z51Node *e, const Z51M6Op *dst);
/* far pointers (D-142): dst's 3 bytes the pointer e; ptr_to an address as the code reaches
 * memory (a word's bank the code's) */
void z51_m6_far_to(Z51 *r, Z51Node *e, const Z51M6Op *dst);
void z51_m6_ptr_to(Z51 *r, Z51Node *e, const Z51M6Op *dst);
/* the runtime's @copy and @fill: the destination, the source (or the value), the count */
void z51_m6_rt_slots(const Z51 *r, Z51M6Op slots[3]);
void z51_m6_word_ax(Z51 *r, Z51Node *e);
void z51_m6_value(Z51 *r, Z51Node *e);
void z51_m6_cond(Z51 *r, Z51Node *e, const char *to, bool when);
void z51_m6_call(Z51 *r, Z51Node *e);
void z51_m6_assign(Z51 *r, Z51Node *target, Z51Node *value);
void z51_m6_block(Z51 *r, Z51Stmt *b);
/* e's value held in a temporary (two bytes, freed by the caller), as a name to compare; its
 * cases' values and ranges (his[k] NULL: a value) compared in a row, a jump to `to` on the
 * first met */
Z51Node *z51_m6_hold(Z51 *r, Z51Node *e);
void z51_m6_match(Z51 *r, Z51Node *v, Z51Node **los, Z51Node **his, int n, const char *to);
void z51_m6_fn(Z51 *r, Z51Fn *f);
/* z51_m6502_program.c: the runtime's routines the code uses; the zero page's areas; branches
 * too far made jumps */
void z51_m6_runtime(Z51 *r);
/* A call to the runtime's routine `name` (@x, or @x.entry): on the 65816 from the interrupt's
 * code its copy's (@ix) when it is the 65816's own (the multiplier's, the divider's) */
void z51_m6_call_rt(Z51 *r, const char *name);
void z51_m6_zero_page(Z51 *r);
void z51_m6_fars(Z51 *r);
/* After the code of a SNES's bank (D-141): the calls into it (@far.f), its copies of the
 * runtime's routines it calls */
void z51_m6_bank_code(Z51 *r, int bank);
/* A call into f's bank (D-134): the trampoline of the code's context (the program's, the
 * interrupt's), made by z51_m6_fars; on the SNES a JSL into f's bank, or out of the code's
 * into the program's (D-141) */
void z51_m6_far_call(Z51 *r, Z51Fn *f);
const char *z51_m6_far_label(Z51 *r, Z51Fn *f); /* (its target, as asm's @far.f) */
bool z51_m6_locals_fit(const Z51 *r);
void z51_m6_branch(Z51 *r, const char *cond, const char *to); /* cond: "eq", "cc"... */
bool z51_m6_relax(Z51 *r);
void z51_m6_peephole(Z51 *r);
/* z51_w65816_words.c: the 65816's words of 16 bits (D-141), once the program is assembled; then
 * the 6502's relaxing */
bool z51_w65816_relax(Z51 *r);
#define Z51_M6_KEEP "\t; @keep" /* the interrupt fn's saving of @r0-@r7, dropped when unused */
/* (an RTS of a function whose result is a flag: the caller reads it) */
#define Z51_M6_FLAGS "\t; @flags"
void z51_m6_bits_assign(Z51 *r, Z51Node *target, Z51Node *value);
bool z51_reaches(Z51Fn *from, Z51Fn *to, int depth); /* whether calls from `from` can reach `to` */
/* the bytes of the current fn's frame kept on the stack round a call of f (a recursive fn calling
 * what can come back to it), or 0 */
int z51_saved_frame(const Z51 *r, Z51Fn *f);
/* z51_gen_expr.c: a call to an inline fn made by handing its arguments on (z51_hands_on), any
 * CPU's */
bool z51_gen_handed_on(Z51 *r, Z51Node *e);
/* an inline fn's locals made the current fn's copies while it is expanded: their own labels,
 * given back by z51_inline_leave */
const char **z51_inline_enter(Z51 *r, Z51Fn *f);
void z51_inline_leave(Z51Fn *f, const char **saved);

/* z51_gen_flow.c: the flow of control by a CPU's own conditions, jumps and blocks */
typedef struct Z51Flow {
    void (*cond)(Z51 *r, Z51Node *e, const char *to, bool when);   /* to `to` when e is `when` */
    void (*jump)(Z51 *r, const char *to);
    void (*block)(Z51 *r, Z51Stmt *b);
    void (*stmt)(Z51 *r, Z51Stmt *s);
    void (*test_start)(Z51 *r);   /* NULL, or what a loop's test at its end needs first */
} Z51Flow;
/* the loop a break or continue (`name`, NULL the innermost) leaves; NULL none */
Z51LoopContext *z51_find_loop(Z51 *r, const char *name);
/* a loop's body `times` times, a break going to brk and a continue to cont */
void z51_loop_body(Z51 *r, const Z51Flow *f, const Z51Stmt *s, const char *brk, const char *cont,
                   int times);
/* if, while, loop, do, break, continue, fall made; false: s is none of them */
bool z51_flow(Z51 *r, const Z51Flow *f, Z51Stmt *s);

/* z51_gen_stmt.c */
void z51_gen_assign(Z51 *r, Z51Node *target, Z51Node *value);
void z51_gen_block(Z51 *r, Z51Stmt *b);
void z51_gen_fn(Z51 *r, Z51Fn *f);
void z51_out_rt(Z51 *r, const char *t);
void z51_out_text(Z51 *r, const char *t);

/* z51_lex.c */
bool z51_parse_number(const char *s, size_t *used, int32_t *v, bool *fixed);
int z51_str_char(const char **pp);
void z51_next(Z51 *r);
Z51Token z51_peek(Z51 *r);
bool z51_is_op(const Z51Token *t, int op);
bool z51_is_word(const Z51Token *t, const char *w);
bool z51_is_keyword(const char *s, int n);
bool z51_is_name(const Z51Token *t);
void z51_expected(Z51 *r, const char *what);
void z51_skip_line(Z51 *r);
bool z51_accept(Z51 *r, int op);
bool z51_expect(Z51 *r, int op);
const char *z51_ident(Z51 *r, const char *what);
void z51_skip_nl(Z51 *r);
void z51_start_statement(Z51 *r);
bool z51_statement_ends(const Z51Token *t);
bool z51_raw_block(Z51 *r, Z51Fn *f, const char **text, int *line);
void z51_start_lexer(Z51 *r, int u);

/* z51_parse_decl.c */
int z51_sym_bank(const Z51Sym *s);
int z51_fn_bank(const Z51Fn *f);
void z51_prescan(Z51 *r, int u);
void z51_parse_unit(Z51 *r, int u);

/* z51_parse_expr.c */
int z51_resolve_alias(Z51 *r, Z51TypeName *t);
int z51_named_type(Z51 *r, const Z51Token *t);
int z51_parse_type(Z51 *r);
int z51_parse_reg(Z51 *r, bool flags);
Z51Node *z51_new_node(Z51 *r, int kind, const Z51Token *at);
Z51Node **z51_node_list(Z51 *r, Z51Node **items, int n);
Z51Node *z51_expr(Z51 *r);

/* z51_parse_stmt.c */
void z51_end_of_statement(Z51 *r);
Z51Sym *z51_new_var(Z51 *r, const char *name, int line, int col);
Z51Stmt *z51_block(Z51 *r);

/* z51_pass.c */
Z51Lines z51_split_out(Z51 *r);
void z51_join_out(Z51 *r, Z51Lines *L);
bool z51_is_comment(const char *l);
bool *z51_lines_of_asm(Z51Lines *L);
bool z51_is_label(const char *l);
int z51_next_line(Z51Lines *L, int i);
void z51_drop(Z51Lines *L, int i);
bool z51_label_named(Z51Lines *L, const char *name, int def);
void z51_peephole(Z51 *r);
int32_t *z51_line_addrs(Z51 *r);
bool z51_relax(Z51 *r);

/* z51_pass_flags.c */
int z51_find_label_line(Z51Lines *L, const char *name);
/* A and the flags (S and P/V as FO) */
enum { Z51_LV_A = 1, Z51_LV_FZ = 2, Z51_LV_FC = 4, Z51_LV_FO = 8, Z51_LV_F = 14 };
/* whether any of `what` may be read from line i on, a RET reading `at_ret` (unsure: read) */
bool z51_af_live_from(Z51Lines *L, int i, int what, int at_ret);
/* what a RET needs (Z51_LV_*: its function's result) from line l on, a function's label; else
 * `now` */
int z51_ret_needs(Z51 *r, const char *l, int now);
void z51_bits_pass(Z51 *r);

/* z51_pass_hl.c */
void z51_assemble(Z51 *r);
void z51_hl_offset_pass(Z51 *r);

/* z51_pass_ix.c */
bool z51_ops_mention_hl(const char *ops);
/* the registers (HL; B; mask's) never read from line i on before written, along the code; _ret
 * and the others: a RET as its function's result says, else it may read them */
bool z51_hl_dead_from(Z51Lines *L, int i, int depth);
bool z51_hl_dead_from_ret(Z51Lines *L, int i, int depth);
bool z51_b_dead_from(Z51Lines *L, int i, int depth);
bool z51_regs_dead_from(Z51Lines *L, int i, int mask);
bool z51_ix_plan(Z51Lines *L, const bool *own, const Z51Routines *RT, int k, int (*loops)[2],
                 int nloops, const int *depth, const Z51Sym *s, Z51IxUse *us, int *nu, int *lo,
                 int *hi, long *gain);
void z51_ix_pass(Z51 *r);

/* z51_pass_known.c */
int z51_insn_changes(const char *l);
bool z51_plain_asm(const char *l, char *t, char *lt, size_t cap);
void z51_loads_pass(Z51 *r);

/* z51_pass_regs.c */
bool z51_cond_word(const char *w);
bool z51_split_insn(const char *l, char *mn, size_t mnn, const char **ops);
/* an instruction's operands (z51_split_insn's) lowercased, without their comment */
void z51_lower_ops(const char *ops, char *out, size_t n);
int z51_line_regs(const char *l, char *call_target, size_t ctn);
int z51_routine_of(Z51Routine *rs, int n, const char *name);
bool z51_label_name(const char *l, char *out, size_t n);
const char *z51_find_name(const char *l, const char *name);

/* The lines that name each name (z51_find_name's: a whole run of letters, digits, '_', '.' and
 * '@'), sorted once, so a pass finds a local's lines without reading every line of the program
 * for each local. Built from the lines as they are; a line dropped or changed afterwards is read
 * again by the caller (the index only narrows where to look). */
typedef struct {
    struct Z51NameRef *refs; /* sorted by name, then line */
    int n;
    char *names;             /* the names' text */
} Z51NameIndex;
Z51NameIndex z51_name_index(const Z51Lines *L);
void z51_name_index_free(Z51NameIndex *x);
/* The lines that name `name`, ascending: their count, the first at *first (z51_name_line). */
int z51_name_lines(const Z51NameIndex *x, const char *name, int *first);
int z51_name_line(const Z51NameIndex *x, int at);
/* z51_pieces.c (D-152) */
/* For the relaxations: whether a jump at line `at` to `target` may be made short. Before the
 * pieces are placed only within one piece, or outside them all (what moves keeps its long
 * jumps); after, always (they only shrink). */
typedef struct Z51PieceLines {
    int *piece;           /* each line's piece (-1: none); NULL once placed */
    Z51NameIndex names;   /* where each target's label is */
} Z51PieceLines;
Z51PieceLines z51_piece_lines(const Z51 *r, const Z51Lines *L);
bool z51_may_shorten(const Z51PieceLines *P, const Z51Lines *L, int at, const char *target);
void z51_piece_lines_free(Z51PieceLines *P);
Z51Routines z51_scan_routines(Z51 *r, Z51Lines *Lp);
void z51_free_routines(Z51Routines *R);
bool z51_dead_at_head(Z51Lines *L, int head, int end, int lo, const char *label, bool word);
void z51_regs_pass(Z51 *r);

/* z51_pass_unread.c */
void z51_unread_pass(Z51 *r);

/* z51_sm83_lower.c (D-154): the Z80 family's lines the SM83 has not made its own, last */
void z51_sm83_lower(Z51 *r);
/* once assembled: LDH where the address is FF00h-FFFFh, then the jumps made short (z51_relax) */
bool z51_sm83_relax(Z51 *r);

/* z51_preprocess.c */
/* The machine's #defines (ZX, CPC or MSX, its name in capitals: ZX48...; its screen mode's,
 * CPC_MODE 1 or MSX_SCREEN 2, when not given), before a program is read: z51_profile.c. */
void z51_predefine(Z51 *r);
/* The screen mode the program starts in: its mode define's (CPC_MODE, MSX_SCREEN), the
 * machine's own for `any` or none. */
int z51_start_mode(Z51 *r);
/* Whether the program has screen mode n (NAME_n defined: the one it starts in, or one it may
 * change to), and how many it has. */
bool z51_has_mode(Z51 *r, int n);
int  z51_mode_count(Z51 *r);
/* Where the program's memory ends (its stack's top): z51_profile.c. */
int32_t z51_memory_top(const Z51 *r);
/* With banks, whether their window is in the program's memory (the 6128's at 4000h): the code
 * and data always there go round it (D-087). */
bool z51_bank_hole(const Z51 *r);
/* Where the code in the ROM ends at most: the profile's, or with banks a window under it (the
 * Game Boy's 4000h: there bank 0 ends, the banks shown after it). */
int32_t z51_rom_end(const Z51 *r);
/* Whether `address` is in the banks' window (false without banks). */
bool z51_in_window(const Z51 *r, int32_t address);
/* the bytes from `from` to `to`, the banks' window left out when they go round it */
long z51_span(const Z51 *r, int32_t from, int32_t to);
/* Whether each bank is an address space of its own (the 65816's: JSL, the data bank), the
 * program's code and constants in bank 0 one of them (D-141). */
bool z51_banks_apart(const Z51 *r);
Z51Define *z51_find_define(Z51 *r, const char *name, size_t n, int u, int line);
void z51_add_define(Z51 *r, const char *name, size_t n, bool has_value, int32_t value, int u,
                    int from);
int z51_load_unit(Z51 *r, int file, int from_unit, int from_line);

/* z51_source.c */
int z51_add_file(Z51 *r, const char *path, char *text, size_t len);
int z51_load_file(Z51 *r, const char *path);
int z51_find_file(Z51 *r, int from, const char *name);
/* `output "cmd" | ...` (D-102, D-133): the commands' output as a file, read once for the same
 * words; -1 after an error at (line, col) of unit u */
int z51_command_output(Z51 *r, int from, const char *const *cmds, int ncmds, int u, int line,
                       int col);
/* After `output`: its commands, "cmd" (| "cmd")..., into cmd; their count, or -1 for anything
 * else (a comment may follow) */
int z51_command_list(const char *s, char cmd[][400], int cap);
void z51_line_text(const Z51 *r, int file, int line, char *out, size_t n);
int z51_unit_line(Z51 *r, int u, const char *s, size_t n, int file, int line);

/* z51_type.c */
Z51TypeInfo *z51_ty(const Z51 *r, int t);
int z51_new_type(Z51 *r, int kind);
void z51_init_types(Z51 *r);
bool z51_same_type(const Z51 *r, int a, int b);
int z51_ptr_to(Z51 *r, int elem);
int z51_fn_type(Z51 *r, const Z51Field *ps, int np, int res);
int z51_array_of(Z51 *r, int elem, int n);
int z51_kind_of(const Z51 *r, int t);
bool z51_is_fnptr(const Z51 *r, int t);
bool z51_is_ptr(const Z51 *r, int t);
bool z51_is_agg(const Z51 *r, int t);
int z51_far_size(const Z51 *r, int elem);
bool z51_is_far(const Z51 *r, int t);
bool z51_byte_like(const Z51 *r, int t);
bool z51_word_like(const Z51 *r, int t);
int z51_size_of(const Z51 *r, int t);
bool z51_is_signed(int t);
bool z51_is_fixed(int t);
bool z51_is_number(int t);
bool z51_is_integer(int t);
const char *z51_tn(const Z51 *r, int t);
const char *z51_atn(const Z51 *r, int t);
bool z51_visible_from(const Z51 *r, int owner, bool priv, int u);
Z51TypeName *z51_find_typename(Z51 *r, const char *s, size_t n);

/* z51_util.c */
void *z51_grow(void *p, int *cap, int need, size_t size);
/* An #include or embed at `line`, `col` of `file` read file `inserted` (once per place). */
void z51_note_insert(Z51 *r, int file, int line, int col, int inserted, bool embed);
void *z51_alloc(Z51 *r, size_t n);
char *z51_str_n(Z51 *r, const char *s, size_t n);
char *z51_str(Z51 *r, const char *s);
char *z51_strf(Z51 *r, const char *fmt, ...) CORE_PRINTF_FMT(2, 3);
const char *z51_cast_text(Z51 *r, const char *type, const Z51Node *value);
int z51_lower(int c);
bool z51_eq_nocase(const char *a, const char *b);
int z51_nocase_n(const char *a, const char *b, size_t n);
bool z51_ident_start(int c);
bool z51_ident_char(int c);
Z51SourcePos z51_unit_pos(const Z51 *r, int u, int line);
void z51_err_at(Z51 *r, int line, int col, const char *fmt, ...) CORE_PRINTF_FMT(4, 5);
void z51_warn_at(Z51 *r, int line, int col, const char *fmt, ...) CORE_PRINTF_FMT(4, 5);
void z51_err_file(Z51 *r, int file, int line, int col, const char *fmt, ...) CORE_PRINTF_FMT(5, 6);
void z51_info_file(Z51 *r, int file, int line, int col, const char *fmt, ...)
    CORE_PRINTF_FMT(5, 6);
void z51_warn_file(Z51 *r, int file, int line, int col, const char *fmt, ...)
    CORE_PRINTF_FMT(5, 6);
/* D-11: a diagnostic with a name, an error or a warning as its kind is, that #allow turns off on
 * its line ("[name]" ends its text) */
void z51_diag_at(Z51 *r, Z51Diag d, int line, int col, const char *fmt, ...)
    CORE_PRINTF_FMT(5, 6);
void z51_diag_file(Z51 *r, Z51Diag d, int file, int line, int col, const char *fmt, ...)
    CORE_PRINTF_FMT(6, 7);
/* #allow on a file's line: the names after it (false: one it does not know, told) */
bool z51_allow(Z51 *r, int file, int line, int col, const char *names, int ul);
/* each #allow that turned nothing off: a warning */
void z51_allows_unused(Z51 *r);

/* The NES's profile with that cartridge (D-134) */
const Z51Profile *z51_nes_profile(Z51Mapper mapper);

#endif /* Z51_Z51_INTERNAL_H */
