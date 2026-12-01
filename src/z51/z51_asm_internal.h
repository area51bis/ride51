/*
 * z51/z51_asm_internal.h - What the files of the assembler share.
 *
 *   z51_asm.c            the passes, lines, labels, symbols, messages, API
 *   z51_asm_expr.c       numbers, characters, expressions, operand lists
 *   z51_asm_insn.c       instructions: operands to z80isa, encoded
 *   z51_asm_directive.c  directives (a table) and conditionals
 *   z51_asm_zx.c         where bytes go (64K, the 128K's and the 6128's banks), the
 *                        Spectrum's memory after BASIC, the .sna files
 */
#ifndef Z51_Z51_ASM_INTERNAL_H
#define Z51_Z51_ASM_INTERNAL_H

#define Z51_ASM_CPC6128 6128   /* DEVICE AMSTRADCPC6128 */

#include "z51/z51_asm.h"

#include "core/array.h"
#include "z80isa/z80isa.h"

#define Z51_ASM_MAX_PASSES  12
#define Z51_ASM_MAX_INCLUDE 32
#define Z51_ASM_MAX_IF      32
#define Z51_ASM_MAX_ERRORS  200
#define Z51_ASM_NAME_MAX    128
#define Z51_ASM_OPERAND_MAX 160
#define Z51_ASM_RAMTOP      0x5D5Bu

typedef struct Z51AsmSymbol {
    char   *name;
    int32_t value;
    int     pass;          /* the last pass that set it; -1 never */
    bool    redefinable;   /* DEFL / = */
    bool    external;      /* z51_asm_define */
} Z51AsmSymbol;

typedef struct Z51AsmFile {
    char  *path;
    char  *text;
    size_t length;
} Z51AsmFile;

typedef struct Z51AsmIf {
    bool active;           /* this branch assembles */
    bool taken;            /* some branch did */
    bool parent;           /* the enclosing one assembles */
    bool in_else;
} Z51AsmIf;

typedef struct Z51AsmOutputAt {
    Z51AsmOutput out;
    int file, line;        /* where it was asked for */
} Z51AsmOutputAt;

struct Z51Asm {
    Z51AsmReader reader;
    void        *reader_user;
    CoreArray    files;            /* Z51AsmFile */
    CoreArray    symbols;          /* Z51AsmSymbol */
    uint32_t    *hash;             /* symbol index + 1; 0 empty */
    size_t       hash_size;
    CoreArray    messages;         /* Z51AsmMessage */
    size_t       errors;
    CoreArray    lines;            /* Z51AsmLine */
    CoreArray    outputs;          /* Z51AsmOutputAt */
    Z80IsaEncoder *encoder;
    uint8_t      memory[65536];
    uint8_t      used[8192];
    uint8_t      banks[8][16384];  /* ZXSPECTRUM128: each bank's C000h (2 and 5: memory) */
    uint8_t      banks_used[8][2048];
    bool         device128;        /* the final pass met DEVICE ZXSPECTRUM128 */
    bool         device6128;       /* or DEVICE AMSTRADCPC6128 (banks 4-7 at 4000h) */
    bool         assembled;

    /* The pass. */
    int      pass;
    bool     final;
    bool     changed;              /* a label moved */
    uint32_t pc;
    bool     pc_wrapped;
    char     global[Z51_ASM_NAME_MAX];
    int      file, line;           /* where we are */
    int      depth;
    bool     ended;
    int      device;               /* 0 none, 48, 128, Z51_ASM_CPC6128 */
    int      bank;                 /* the bank in slot 3 (the 128K), slot 1 (the 6128) */
    uint16_t ramtop;               /* the last DEVICE ZXSPECTRUM48's, of the pass before */
    uint16_t ramtop_seen;          /* the last one in this pass */
    bool     zx_ready;             /* the memory prepared in this pass */
    Z51AsmIf ifs[Z51_ASM_MAX_IF];
    int      nif;
    uint32_t line_pc;
    int      line_bytes;
};

/* z51_asm.c */
void z51_asm_message(Z51Asm *a, bool warning, const char *fmt, ...) CORE_PRINTF_FMT(3, 4);
#define Z51_ASM_ERROR(a, ...) z51_asm_message((a), false, __VA_ARGS__)
/* Errors that depend on values: only in the last pass. */
#define Z51_ASM_FINAL_ERROR(a, ...)                     \
    do {                                                \
        if ((a)->final) {                               \
            z51_asm_message((a), false, __VA_ARGS__);   \
        }                                               \
    } while (0)
Z51AsmSymbol *z51_asm_find_symbol(const Z51Asm *a, const char *name);
bool z51_asm_full_name(Z51Asm *a, const char *s, size_t n, char *out);
/* Whether the symbol's value counts in this pass. */
bool z51_asm_symbol_known(const Z51Asm *a, const Z51AsmSymbol *s);
int  z51_asm_load_file(Z51Asm *a, const char *path);
void z51_asm_run_file(Z51Asm *a, int file);
void z51_asm_resolve(Z51Asm *a, const char *name, char *out, size_t size);
bool z51_asm_same_word(const char *s, size_t n, const char *word);
bool z51_asm_ident_start(int c);
bool z51_asm_ident_char(int c);
const char *z51_asm_skip_space(const char *s);

/* z51_asm_expr.c */
bool z51_asm_parse_number(const char *s, const char **end, int32_t *out);
int  z51_asm_string_char(const char **p, char quote);
/* A whole expression (the text must end there). `unknown`: it used a
 * symbol not known yet. False (with an error) when it is not one. */
bool z51_asm_eval(Z51Asm *a, const char *s, int32_t *out, bool *unknown);
/* One value that must be known now (ORG, DS, IF...). */
bool z51_asm_known(Z51Asm *a, const char *s, int32_t *out, const char *what);
/* Splits at top-level commas (af' is not a quote); returns the count, which
 * may be more than `max`. */
int  z51_asm_split(const char *s, char out[][Z51_ASM_OPERAND_MAX], int max);
/* The matching close of the bracket at s[0], or NULL. */
const char *z51_asm_match_close(const char *s);

/* z51_asm_insn.c */
bool z51_asm_instruction(Z51Asm *a, const char *mnemonic, const char *rest);

/* z51_asm_directive.c */
bool z51_asm_conditional(Z51Asm *a, const char *word, const char *rest);
bool z51_asm_active(const Z51Asm *a);
bool z51_asm_directive(Z51Asm *a, const char *word, const char *rest);

/* z51_asm_zx.c */
void z51_asm_emit(Z51Asm *a, int value);
void z51_asm_emit_byte(Z51Asm *a, int32_t value, bool unknown);
void z51_asm_emit_word(Z51Asm *a, int32_t value, bool unknown);
uint8_t *z51_asm_cell(Z51Asm *a, uint32_t address, uint8_t **used, int *bit);
void z51_asm_zx_init_memory(Z51Asm *a);
bool z51_asm_zx_stack_intact(const Z51Asm *a, uint16_t *sp);
int  z51_asm_line_bank(const Z51Asm *a, uint32_t address);

#endif /* Z51_Z51_ASM_INTERNAL_H */
