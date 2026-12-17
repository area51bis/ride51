/*
 * z51/z51_asm_internal.h - What the files of the assembler share.
 *
 *   z51_asm.c            the passes, lines, labels, symbols, messages, API
 *   z51_asm_expr.c       numbers, characters, expressions, operand lists
 *   z51_asm_insn.c       the Z80's instructions: operands to z80isa, encoded
 *   z51_asm_ca65.c       ca65's operands (the 6502's, the 65816's) to a CPU's modes, encoded
 *   z51_asm_m6502.c      the 6502's modes and encoding (m6502isa)
 *   z51_asm_w65816.c     the 65816's modes and encoding (w65816isa), its immediates' widths
 *   z51_asm_directive.c  directives (a table) and conditionals
 *   z51_asm_zx.c         where bytes go (64K, the banks of the devices that have them: the
 *                        128K's, the 6128's, the Sega mapper's), the Spectrum's memory after
 *                        BASIC, the .sna files
 */
#ifndef Z51_Z51_ASM_INTERNAL_H
#define Z51_Z51_ASM_INTERNAL_H

#define Z51_ASM_CPC6128 6128   /* DEVICE AMSTRADCPC6128 */
#define Z51_ASM_SEGA    315    /* DEVICE SEGAMAPPER (the 315-5235's slot 2) */
#define Z51_ASM_ASCII16 16     /* DEVICE MSXASCII16 (an MSX MegaROM's page 1) */
#define Z51_ASM_MAPPER  2      /* DEVICE MSXMAPPER (the MSX2's memory mapper at page 1) */
#define Z51_ASM_NES     6502   /* DEVICE NESBANKS (a NES mapper's 16 KB at 8000h) */
#define Z51_ASM_SNES    65816  /* DEVICE SNESLOROM (a LoROM cartridge's 32 KB banks at 8000h) */
#define Z51_ASM_MBC5    5      /* DEVICE GBMBC5 (a Game Boy MBC5 cartridge's 16 KB at 4000h) */

#include "z51/z51_asm.h"

#include "core/array.h"
#include "m6502isa/m6502isa.h"
#include "sm83isa/sm83isa.h"
#include "spc700isa/spc700isa.h"
#include "w65816isa/w65816isa.h"
#include "z80isa/z80isa.h"

#define Z51_ASM_BANK_MAX 0x8000u   /* a bank's bytes (its device's size of them), then its used
                                    bits (BANK_MAX / 8) */

/* A device with banks (z51_asm_zx.c's table): PAGE n shows bank n in the `size` bytes at `window`
 * (SLOT `slot`); banks `first` to `last` are memory of their own, those of `same` the 64K's
 * at their address (the 128K's 5 and 2; the 6128's 1, the window itself: no bank). */
typedef struct Z51AsmBanked {
    const char *name;           /* DEVICE's: "zxspectrum128" */
    int         id;             /* Z51Asm.device */
    uint16_t    window;
    uint16_t    size;           /* a bank's bytes: 16 KB, the SNES's 32 KB */
    uint8_t     slot;
    uint8_t     first, last;
    uint8_t     start;          /* the bank shown at DEVICE */
    struct {
        int8_t   bank;          /* -1: none */
        uint16_t at;
    } same[2];
    const char *pages;          /* PAGE's error: "the 128K has banks 0 to 7" */
} Z51AsmBanked;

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
    M6502IsaEncoder *encoder_6502;
    Sm83IsaEncoder *encoder_sm83;
    Z51AsmCpu    cpu_start;        /* z51_asm_set_cpu's */
    Z51AsmCpu    cpu;              /* the pass's, CPU's */
    unsigned     widths;           /* the 65816's immediates: W65816ISA_M8 | W65816ISA_X8 */
    uint8_t      memory[65536];
    uint8_t      used[8192];
    uint8_t     *banks[Z51_BANK_COUNT];   /* each bank of its own, written: its bytes and used
                                             bits (Z51_ASM_BANK_SIZE); NULL none written */
    const Z51AsmBanked *banked;    /* the final pass's last device with banks; NULL none */
    bool         assembled;

    /* The pass. */
    int      pass;
    bool     final;
    bool     changed;              /* a label moved */
    uint32_t pc;
    bool     pc_wrapped;
    bool     displaced;            /* DISP: the code is assembled for another address */
    int32_t  disp;                 /* that address less where it goes (0 out of DISP) */
    char     global[Z51_ASM_NAME_MAX];
    int      file, line;           /* where we are */
    int      depth;
    bool     ended;
    int      device;               /* 0 none, 48, 128, Z51_ASM_CPC6128, Z51_ASM_SEGA,
                                    * Z51_ASM_ASCII16, Z51_ASM_MAPPER */
    int      bank;                 /* the bank in the window of a device with banks */
    uint16_t ramtop;               /* the last DEVICE ZXSPECTRUM48's, of the pass before */
    uint16_t ramtop_seen;          /* the last one in this pass */
    bool     zx_ready;             /* the memory prepared in this pass */
    Z51AsmIf ifs[Z51_ASM_MAX_IF];
    int      nif;
    uint32_t line_pc;              /* as the code sees it (DISP's) */
    int      line_bytes;
    uint8_t  line_widths;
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
/* `s` (n bytes) without the blanks around it: its start in `out`, its length. */
size_t z51_asm_trim(const char *s, size_t n, const char **out);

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

/* z51_asm_insn.c, z51_asm_m6502.c, z51_asm_w65816.c, z51_asm_spc700.c, z51_asm_sm83.c: an
 * instruction of the CPU, or false when it has no such operation */
bool z51_asm_instruction(Z51Asm *a, const char *mnemonic, const char *rest);
bool z51_asm_instruction_6502(Z51Asm *a, const char *mnemonic, const char *rest);
bool z51_asm_instruction_65816(Z51Asm *a, const char *mnemonic, const char *rest);
bool z51_asm_instruction_spc700(Z51Asm *a, const char *mnemonic, const char *rest);
bool z51_asm_instruction_sm83(Z51Asm *a, const char *mnemonic, const char *rest);

/* z51_asm_ca65.c: ca65's operands, read into the modes of a CPU's tables (its isa's, -1 none)
 * and encoded by it */
enum { Z51_CA65_MODES = 8, Z51_CA65_MAX_LENGTH = 4 };
typedef enum Z51Ca65Size { Z51_CA65_ANY, Z51_CA65_DIRECT, Z51_CA65_ABSOLUTE, Z51_CA65_LONG }
    Z51Ca65Size;
typedef enum Z51Ca65Encoded { Z51_CA65_OK, Z51_CA65_NO_FORM, Z51_CA65_RANGE } Z51Ca65Encoded;
/* An operand read: the modes it may be, in the order they are tried; its value. */
typedef struct Z51Ca65Operand {
    int         modes[Z51_CA65_MODES];
    int         count;
    int32_t     value;
    bool        unknown;   /* the value used a symbol not known yet */
    Z51Ca65Size size;      /* what its prefix asks */
} Z51Ca65Operand;
/* `v`, `v,x`, `v,y`, `v,s` (index 0 none): the modes by the address's size (direct, absolute,
 * long) */
typedef struct Z51Ca65Indexed {
    char index;
    int  sizes[3];
} Z51Ca65Indexed;
/* `(v)`, `(v,x)` (inner), `(v),y` (outer), `[v]`...: the direct page's and the absolute's */
typedef struct Z51Ca65Bracketed {
    char open, inner, outer;
    int  direct, absolute;
} Z51Ca65Bracketed;
typedef struct Z51Ca65Cpu {
    const Z51Ca65Indexed   *indexed;
    size_t                  nindexed;
    const Z51Ca65Bracketed *bracketed;
    size_t                  nbracketed;
    int                     implied, accumulator;
    const int              *immediate;   /* its immediates' modes, to -1 */
    /* the operands into the operand (zeroed): z51_ca65_operands with the operation's own */
    bool (*operands)(Z51Asm *a, int op, const char *rest, Z51Ca65Operand *o);
    Z51Ca65Encoded (*encode)(Z51Asm *a, int op, int mode, int32_t value, uint8_t *bytes,
                             size_t *length);
    /* a precise message for a known value out of the mode's range */
    void (*range_error)(Z51Asm *a, int mode, int32_t value);
    void (*after)(Z51Asm *a, int op, const Z51Ca65Operand *o);   /* NULL, or what follows */
} Z51Ca65Cpu;
/* A value with its prefix (z: a: f:); `#v` (s at the #) with its part taken */
bool z51_ca65_value(Z51Asm *a, const char *text, Z51Ca65Operand *o);
bool z51_ca65_immediate(Z51Asm *a, const char *s, Z51Ca65Operand *o);
/* The operands' modes by the CPU's tables (`branch`: the operation's relative mode, -1 none);
 * false (no error yet) when they are none of its forms */
bool z51_ca65_operands(Z51Asm *a, const Z51Ca65Cpu *cpu, int branch, const char *rest,
                       Z51Ca65Operand *o);
/* The instruction `op` (`mnemonic` for messages) assembled: its forms tried in order */
bool z51_ca65_instruction(Z51Asm *a, const Z51Ca65Cpu *cpu, int op, const char *mnemonic,
                          const char *rest);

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
/* The device with banks of `device` (Z51Asm.device), of DEVICE's word; NULL none. */
const Z51AsmBanked *z51_asm_banked(int device);
const Z51AsmBanked *z51_asm_banked_named(const char *word, size_t length);
/* Where bank `bank` of `d` is in the 64K (its `same`), else -1; whether PAGE takes it. */
int32_t z51_asm_same(const Z51AsmBanked *d, int bank);
bool    z51_asm_page_ok(const Z51AsmBanked *d, int bank);

#endif /* Z51_Z51_ASM_INTERNAL_H */
