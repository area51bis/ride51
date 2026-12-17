/*
 * ide/lang/IDELanguages.cpp - The languages of the editor: their lexer
 * descriptors (keyword tables kept sorted, and in lower case where case is
 * ignored: IDESpecLexer checks it in debug builds) and the registry by
 * file name (see IDELanguages.h).
 */
#include "ide/lang/IDELanguages.h"

#include <string.h>

#include "core/path.h"
#include "ide/lang/IDEAsmAnalysis.h"
#include "ide/lang/IDEZ51Analysis.h"
#include "m6502isa/m6502isa.h"
#include "m68kisa/m68kisa.h"
#include "sm83isa/sm83isa.h"
#include "w65816isa/w65816isa.h"

#include <stdio.h>
#include <stdlib.h>

#define WORDS(table, kind) { table, CORE_ARRAY_COUNT(table), kind }

/* ---- C and C++ ----------------------------------------------------------- */

static const char *const C_KEYWORDS[] = {
    "auto", "break", "case", "const", "continue", "default", "do", "else", "enum", "extern",
    "for", "goto", "if", "inline", "register", "restrict", "return", "sizeof", "static",
    "struct", "switch", "typedef", "union", "volatile", "while",
};
static const char *const C_TYPES[] = {
    "_Bool", "_Complex", "char", "double", "float", "int", "long", "short", "signed",
    "unsigned", "void",
};
static const char *const CPP_KEYWORDS[] = {
    "asm", "auto", "break", "case", "catch", "class", "const", "const_cast", "continue",
    "default", "delete", "do", "dynamic_cast", "else", "enum", "explicit", "extern", "for",
    "friend", "goto", "if", "inline", "mutable", "namespace", "new", "operator", "private",
    "protected", "public", "register", "reinterpret_cast", "restrict", "return", "sizeof",
    "static", "static_cast", "struct", "switch", "template", "this", "throw", "try", "typedef",
    "typeid", "typename", "union", "using", "virtual", "volatile", "while",
};
static const char *const CPP_TYPES[] = {
    "_Bool", "_Complex", "bool", "char", "double", "float", "int", "long", "short", "signed",
    "unsigned", "void", "wchar_t",
};

/* Types of the standard library that are no keyword (most end in "_t",
 * which the spec's suffix covers), and named constants in small letters. */
static const char *const C_LIBRARY_TYPES[] = {
    "FILE", "bool", "jmp_buf", "va_list", "wchar_t",
};
static const char *const CPP_LIBRARY_TYPES[] = {
    "FILE", "jmp_buf", "va_list",
};
static const char *const C_CONSTANTS[] = {
    "false", "true",
};
static const char *const CPP_CONSTANTS[] = {
    "false", "nullptr", "true",
};

static const char *const C_COMMENTS[] = { "//", NULL };
/* The basic types are keywords (as code editors color them); TYPE is
 * for named types. */
static const IDEKeywords C_WORDS[] = { WORDS(C_KEYWORDS, UI_TOKEN_KEYWORD),
                                       WORDS(C_TYPES, UI_TOKEN_KEYWORD),
                                       WORDS(C_LIBRARY_TYPES, UI_TOKEN_TYPE),
                                       WORDS(C_CONSTANTS, UI_TOKEN_CONSTANT) };
static const IDEKeywords CPP_WORDS[] = { WORDS(CPP_KEYWORDS, UI_TOKEN_KEYWORD),
                                         WORDS(CPP_TYPES, UI_TOKEN_KEYWORD),
                                         WORDS(CPP_LIBRARY_TYPES, UI_TOKEN_TYPE),
                                         WORDS(CPP_CONSTANTS, UI_TOKEN_CONSTANT) };
static const char C_OPERATORS[] = "+-*/%=<>!&|^~?:;,.()[]{}";
static const char *const C_TYPE_INTRODUCERS[] = { "enum", "struct", "union", NULL };
static const char *const CPP_TYPE_INTRODUCERS[] = { "class", "enum", "struct", "union", NULL };
static const char *const C_MEMBERS[] = { ".", "->", NULL };
/* The preprocessor's conditionals fold (D-119), as the braces. */
static const IDEFoldWord C_FOLD_WORDS[] = {
    { "#if", 0, true }, { "#ifdef", 0, true }, { "#ifndef", 0, true }, { "#endif", 0, false },
    { NULL, 0, false },
};

static const IDELexerSpec C_SPEC = {
    C_COMMENTS, "/*", "*/", "\"'", '\\', '#', true, C_WORDS, CORE_ARRAY_COUNT(C_WORDS),
    NULL, NULL, C_OPERATORS, false, false, false,
    C_TYPE_INTRODUCERS, C_MEMBERS, "_t", true, true, true, true,
    NULL, NULL, "{}", C_FOLD_WORDS,
};

static const IDELexerSpec CPP_SPEC = {
    C_COMMENTS, "/*", "*/", "\"'", '\\', '#', true, CPP_WORDS, CORE_ARRAY_COUNT(CPP_WORDS),
    NULL, NULL, C_OPERATORS, false, false, false,
    CPP_TYPE_INTRODUCERS, C_MEMBERS, "_t", true, true, true, true,
    NULL, NULL, "{}", C_FOLD_WORDS,
};

/* ---- x86 assembly (NASM, MASM syntax: JWasm, Watcom WASM) ------------------ */

static const char *const X86_INSTRUCTIONS[] = {
    "aaa", "aad", "aam", "aas", "adc", "add", "and", "arpl", "bound", "bsf", "bsr", "bswap",
    "bt", "btc", "btr", "bts", "call", "cbw", "cdq", "clc", "cld", "cli", "clts", "cmc", "cmp",
    "cmps", "cmpsb", "cmpsd", "cmpsw", "cmpxchg", "cwd", "cwde", "daa", "das", "dec", "div",
    "enter", "fadd", "fcom", "fcomp", "fdiv", "fild", "finit", "fistp", "fld", "fmul", "fst",
    "fstp", "fsub", "fwait", "hlt", "idiv", "imul", "in", "inc", "ins", "insb", "insd", "insw",
    "int", "into", "invd", "invlpg", "iret", "iretd", "ja", "jae", "jb", "jbe", "jc", "jcxz",
    "je", "jecxz", "jg", "jge", "jl", "jle", "jmp", "jna", "jnae", "jnb", "jnbe", "jnc", "jne",
    "jng", "jnge", "jnl", "jnle", "jno", "jnp", "jns", "jnz", "jo", "jp", "jpe", "jpo", "js",
    "jz", "lahf", "lar", "lds", "lea", "leave", "les", "lfs", "lgdt", "lgs", "lidt", "lldt",
    "lmsw", "lock", "lods", "lodsb", "lodsd", "lodsw", "loop", "loope", "loopne", "loopnz",
    "loopz", "lsl", "lss", "ltr", "mov", "movs", "movsb", "movsd", "movsw", "movsx", "movzx",
    "mul", "neg", "nop", "not", "or", "out", "outs", "outsb", "outsd", "outsw", "pop", "popa",
    "popad", "popf", "popfd", "push", "pusha", "pushad", "pushf", "pushfd", "rcl", "rcr", "rep",
    "repe", "repne", "repnz", "repz", "ret", "retf", "rol", "ror", "sahf", "sal", "sar", "sbb",
    "scas", "scasb", "scasd", "scasw", "seta", "setae", "setb", "setbe", "setc", "sete", "setg",
    "setge", "setl", "setle", "setna", "setnc", "setne", "setng", "setnl", "setno", "setnp",
    "setns", "setnz", "seto", "setp", "sets", "setz", "sgdt", "shl", "shld", "shr", "shrd",
    "sidt", "sldt", "smsw", "stc", "std", "sti", "stos", "stosb", "stosd", "stosw", "str",
    "sub", "test", "verr", "verw", "wait", "wbinvd", "xadd", "xchg", "xlat", "xlatb", "xor",
};
static const char *const X86_REGISTERS[] = {
    "ah", "al", "ax", "bh", "bl", "bp", "bx", "ch", "cl", "cr0", "cr2", "cr3", "cr4", "cs",
    "cx", "dh", "di", "dl", "dr0", "dr1", "dr2", "dr3", "dr6", "dr7", "ds", "dx", "eax", "ebp",
    "ebx", "ecx", "edi", "edx", "eip", "es", "esi", "esp", "fs", "gs", "ip", "si", "sp", "ss",
    "st", "st0", "st1", "st2", "st3", "st4", "st5", "st6", "st7",
};
static const char *const X86_DIRECTIVES[] = {
    "%assign", "%define", "%elif", "%else", "%endif", "%endmacro", "%endrep", "%if", "%ifdef",
    "%ifndef", "%include", "%macro", "%rep", "%undef", ".286", ".386", ".387", ".486", ".8086",
    ".code", ".data", ".model", ".stack", "align", "assume", "at", "bits", "byte", "cpu", "db",
    "dd", "dq", "dt", "dup", "dw", "dword", "end", "endm", "endp", "ends", "endstruc", "equ",
    "extern", "extrn", "far", "global", "iend", "incbin", "include", "istruc", "label",
    "length", "local", "macro", "near", "offset", "org", "proc", "ptr", "public", "qword",
    "resb", "resd", "resq", "rest", "resw", "section", "seg", "segment", "short", "size",
    "struc", "tbyte", "times", "type", "use16", "use32", "word",
};

static const char *const ASM_COMMENTS[] = { ";", NULL };
static const IDEKeywords X86_WORDS[] = { WORDS(X86_INSTRUCTIONS, UI_TOKEN_KEYWORD),
                                         WORDS(X86_REGISTERS, UI_TOKEN_REGISTER),
                                         WORDS(X86_DIRECTIVES, UI_TOKEN_DIRECTIVE) };
static const char ASM_OPERATORS[] = "+-*/%=<>&|^~(),[]";

/* NASM's and MASM's blocks: conditionals, macros, repeats, procedures, structures (MASM's
 * STRUC and SEGMENT both end with ENDS). */
static const IDEFoldWord X86_FOLD_WORDS[] = {
    { "%if", 0, true }, { "%ifdef", 0, true }, { "%ifndef", 0, true }, { "%endif", 0, false },
    { "%macro", 1, true }, { "%endmacro", 1, false }, { "%rep", 2, true }, { "%endrep", 2, false },
    { "macro", 3, true }, { "endm", 3, false }, { "proc", 4, true }, { "endp", 4, false },
    { "struc", 5, true }, { "segment", 5, true }, { "ends", 5, false }, { "endstruc", 5, false },
    { "istruc", 6, true }, { "iend", 6, false },
    { NULL, 0, false },
};

static const IDELexerSpec X86_SPEC = {
    ASM_COMMENTS, NULL, NULL, "\"'`", 0, 0, false, X86_WORDS, CORE_ARRAY_COUNT(X86_WORDS),
    ".%@?$", "$", ASM_OPERATORS, true, false, false,
    NULL, NULL, NULL, false, false, false, true,
    NULL, NULL, NULL, X86_FOLD_WORDS,
};

/* ---- Z80 assembly (SjASMPlus, z88dk) --------------------------------------- */

static const char *const Z80_INSTRUCTIONS[] = {
    "adc", "add", "and", "bit", "call", "ccf", "cp", "cpd", "cpdr", "cpi", "cpir", "cpl", "daa",
    "dec", "di", "djnz", "ei", "ex", "exx", "halt", "im", "in", "inc", "ind", "indr", "ini",
    "inir", "jp", "jr", "ld", "ldd", "lddr", "ldi", "ldir", "neg", "nop", "or", "otdr", "otir",
    "out", "outd", "outi", "pop", "push", "res", "ret", "reti", "retn", "rl", "rla", "rlc",
    "rlca", "rld", "rr", "rra", "rrc", "rrca", "rrd", "rst", "sbc", "scf", "set", "sla", "sll",
    "sra", "srl", "sub", "xor",
};
static const char *const Z80_REGISTERS[] = {
    "a", "af", "af'", "b", "bc", "c", "d", "de", "e", "f", "h", "hl", "i", "ix", "ixh", "ixl", "iy",
    "iyh", "iyl", "l", "m", "nc", "nz", "p", "pc", "pe", "po", "r", "sp", "z",
};
static const char *const Z80_DIRECTIVES[] = {
    "align", "binary", "db", "defb", "defc", "define", "defm", "defs", "defw", "device", "dm", "ds",
    "dw", "dz", "else", "end", "endif", "endm", "endmodule", "ends", "equ", "if", "ifdef",
    "ifndef", "incbin", "include", "macro", "module", "org", "output", "savebin", "savesna",
    "savetap", "struct",
};

static const IDEKeywords Z80_WORDS[] = { WORDS(Z80_INSTRUCTIONS, UI_TOKEN_KEYWORD),
                                         WORDS(Z80_REGISTERS, UI_TOKEN_REGISTER),
                                         WORDS(Z80_DIRECTIVES, UI_TOKEN_DIRECTIVE) };

/* SjASMPlus's and z80asm's blocks: conditionals, macros, modules, structures. */
static const IDEFoldWord Z80_FOLD_WORDS[] = {
    { "if", 0, true }, { "ifdef", 0, true }, { "ifndef", 0, true }, { "endif", 0, false },
    { "macro", 1, true }, { "endm", 1, false }, { "module", 2, true }, { "endmodule", 2, false },
    { "struct", 3, true }, { "ends", 3, false },
    { NULL, 0, false },
};

static const IDELexerSpec Z80_SPEC = {
    ASM_COMMENTS, NULL, NULL, "\"'", 0, 0, false, Z80_WORDS, CORE_ARRAY_COUNT(Z80_WORDS),
    "._@'", "$#%", ASM_OPERATORS, true, false, false,
    NULL, NULL, NULL, false, false, false, true,
    NULL, NULL, NULL, Z80_FOLD_WORDS,
};

/* ---- 6502 assembly (asm6f, ca65, MADS) ----------------------------------- */

/* The instructions are m6502isa's (its names sorted), filled before LANGUAGES is made: the
 * lexer's constructor checks them, and one file's statics are made in their order. */
static const char *M6502_INSTRUCTIONS[M6502ISA_OP_COUNT];

static bool fillM6502Instructions()
{
    for (int i = 0; i < M6502ISA_OP_COUNT; i++) {
        M6502_INSTRUCTIONS[i] = m6502isa_op_name((M6502IsaOp)i);
    }
    return true;
}

static const bool M6502_FILLED = fillM6502Instructions();

static const char *const M6502_ALIASES[] = { "ahx", "xaa" };   /* asm6f's SHA and ANE */
static const char *const M6502_REGISTERS[] = { "a", "x", "y" };
/* ca65's directives (the 6502's and the 65816's). */
static const char *const CA65_DIRECTIVES[] = {
    ".addr", ".align", ".asciiz", ".assert", ".bankbytes", ".bss", ".byt", ".byte", ".charmap",
    ".code", ".data", ".dbyt", ".define", ".dword", ".else", ".elseif", ".endenum", ".endif",
    ".endmac", ".endmacro", ".endproc", ".endrep", ".endrepeat", ".endscope", ".endstruct",
    ".endunion", ".enum", ".error", ".export", ".exportzp", ".faraddr", ".fatal", ".feature",
    ".global", ".globalzp", ".hibyte", ".hibytes", ".if", ".ifblank", ".ifdef", ".ifnblank",
    ".ifndef", ".import", ".importzp", ".incbin", ".include", ".lobyte", ".lobytes", ".local",
    ".mac", ".macpack", ".macro", ".org", ".out", ".p02", ".proc", ".repeat", ".res", ".rodata",
    ".scope", ".segment", ".setcpu", ".sizeof", ".struct", ".tag", ".undef", ".undefine", ".union",
    ".warning", ".word", ".zeropage",
};
static const char *const ASM6F_DIRECTIVES[] = {
    "align", "base", "bin", "byte", "db", "dc.b", "dc.w", "dcb",
    "dcw", "dh", "dl", "ds.b", "ds.w", "dsb", "dsw", "dw", "else", "elseif", "ende", "endif",
    "endinl", "endm", "endr", "enum", "equ", "error", "fillvalue", "hex", "hunstable", "if",
    "ifdef", "ifndef", "ignorenl", "incbin", "include", "incsrc", "ineschr", "inesmap", "inesmir",
    "inesprg", "macro", "nes2bram", "nes2chrbram", "nes2chrram", "nes2prgram", "nes2sub", "nes2tv",
    "nes2vs", "org", "pad", "rept", "unstable", "word",
};

/* MADS's, besides ca65's and asm6f's of the same name. */
static const char *const MADS_DIRECTIVES[] = {
    ".adr", ".array", ".by", ".cb", ".def", ".ds", ".dword", ".echo", ".enda", ".endl", ".endm",
    ".endp", ".endpg", ".endr", ".ends", ".endt", ".endw", ".exit", ".exitm", ".extrn", ".fl",
    ".get", ".he", ".hi", ".len", ".link", ".lo", ".long", ".nowarn", ".pages", ".print",
    ".public", ".put", ".reloc", ".rept", ".sav", ".sb", ".sizeof", ".test", ".use", ".using",
    ".var", ".while", ".wo", ".zpvar", "blk", "dta", "end", "ert", "icl", "ini", "ins", "lmb",
    "nmb", "opt", "rmb", "run", "smb",
};

static const IDEKeywords M6502_WORDS[] = {
    { M6502_INSTRUCTIONS, M6502ISA_OP_COUNT, UI_TOKEN_KEYWORD },
    WORDS(M6502_ALIASES, UI_TOKEN_KEYWORD),
    WORDS(M6502_REGISTERS, UI_TOKEN_REGISTER),
    WORDS(CA65_DIRECTIVES, UI_TOKEN_DIRECTIVE),
    WORDS(ASM6F_DIRECTIVES, UI_TOKEN_DIRECTIVE),
    WORDS(MADS_DIRECTIVES, UI_TOKEN_DIRECTIVE),
};
static const char M6502_OPERATORS[] = "+-*/%=<>&|^~(),[]#!";

/* ca65's blocks. */
#define CA65_FOLD_WORDS                                                                       \
    { ".if", 0, true }, { ".ifdef", 0, true }, { ".ifndef", 0, true }, { ".ifblank", 0, true }, \
    { ".ifnblank", 0, true }, { ".endif", 0, false },                                        \
    { ".macro", 1, true }, { ".mac", 1, true }, { ".endmacro", 1, false },                   \
    { ".endmac", 1, false }, { ".proc", 2, true }, { ".endproc", 2, false },                 \
    { ".scope", 3, true }, { ".endscope", 3, false }, { ".struct", 4, true },                \
    { ".endstruct", 4, false }, { ".union", 5, true }, { ".endunion", 5, false },            \
    { ".enum", 6, true }, { ".endenum", 6, false }, { ".repeat", 7, true },                  \
    { ".endrep", 7, false }, { ".endrepeat", 7, false }

/* ca65's, asm6f's and MADS's blocks (MADS's .if, .macro, .proc, .struct and .enum are
 * ca65's, their ends its own). */
static const IDEFoldWord M6502_FOLD_WORDS[] = {
    CA65_FOLD_WORDS,
    { "if", 8, true }, { "ifdef", 8, true }, { "ifndef", 8, true }, { "endif", 8, false },
    { "macro", 9, true }, { "endm", 9, false }, { "rept", 10, true }, { "endr", 10, false },
    { "enum", 11, true }, { "ende", 11, false },
    { ".endm", 1, false }, { ".endp", 2, false }, { ".ends", 4, false }, { ".ende", 6, false },
    { ".local", 12, true }, { ".endl", 12, false }, { ".rept", 13, true }, { ".endr", 13, false },
    { ".while", 14, true }, { ".endw", 14, false }, { ".array", 15, true },
    { ".enda", 15, false },
    { NULL, 0, false },
};

static const IDELexerSpec M6502_SPEC = {
    ASM_COMMENTS, NULL, NULL, "\"'", 0, 0, false, M6502_WORDS, CORE_ARRAY_COUNT(M6502_WORDS),
    "._@", "$%", M6502_OPERATORS, true, false, false,
    NULL, NULL, NULL, false, false, false, true,
    NULL, NULL, NULL, M6502_FOLD_WORDS,
};

/* ---- 65816 assembly (ca65) ---------------------------------------------- */

/* The instructions are w65816isa's (its names sorted), filled as the 6502's. */
static const char *W65816_INSTRUCTIONS[W65816ISA_OP_COUNT];

static bool fillW65816Instructions()
{
    for (int i = 0; i < W65816ISA_OP_COUNT; i++) {
        W65816_INSTRUCTIONS[i] = w65816isa_op_name((W65816IsaOp)i);
    }
    return true;
}

static const bool W65816_FILLED = fillW65816Instructions();

static const char *const W65816_REGISTERS[] = { "a", "s", "x", "y" };
/* ca65's of the 65816 alone: the registers' sizes, its CPU, its parts of an address. */
static const char *const CA65_65816_DIRECTIVES[] = {
    ".a16", ".a8", ".bankbyte", ".hiword", ".i16", ".i8", ".loword", ".p816", ".smart",
};

static const IDEKeywords W65816_WORDS[] = {
    { W65816_INSTRUCTIONS, W65816ISA_OP_COUNT, UI_TOKEN_KEYWORD },
    WORDS(W65816_REGISTERS, UI_TOKEN_REGISTER),
    WORDS(CA65_DIRECTIVES, UI_TOKEN_DIRECTIVE),
    WORDS(CA65_65816_DIRECTIVES, UI_TOKEN_DIRECTIVE),
};

static const IDEFoldWord W65816_FOLD_WORDS[] = {
    CA65_FOLD_WORDS,
    { NULL, 0, false },
};

static const IDELexerSpec W65816_SPEC = {
    ASM_COMMENTS, NULL, NULL, "\"'", 0, 0, false, W65816_WORDS, CORE_ARRAY_COUNT(W65816_WORDS),
    "._@", "$%", M6502_OPERATORS, true, false, false,
    NULL, NULL, NULL, false, false, false, true,
    NULL, NULL, NULL, W65816_FOLD_WORDS,
};

/* ---- SM83 assembly (RGBDS) ----------------------------------------------- */

/* The instructions are sm83isa's (its names sorted, db a directive), filled as the 6502's. */
static const char *SM83_INSTRUCTIONS[SM83ISA_OP_COUNT];
static size_t      SM83_INSTRUCTION_COUNT;

static bool fillSm83Instructions()
{
    for (int i = 0; i < SM83ISA_OP_COUNT; i++) {
        if (i != SM83ISA_DB) {
            SM83_INSTRUCTIONS[SM83_INSTRUCTION_COUNT++] = sm83isa_op_name((Sm83IsaOp)i);
        }
    }
    return true;
}

static const bool SM83_FILLED = fillSm83Instructions();

static const char *const SM83_ALIASES[] = { "ldd", "ldi" };   /* ld [hl-] and [hl+] */
static const char *const SM83_REGISTERS[] = {
    "a", "af", "b", "bc", "c", "d", "de", "e", "h", "hl", "hld", "hli", "l", "nc", "nz", "sp", "z",
};
/* RGBDS's directives, its sections' types among them. */
static const char *const RGBDS_DIRECTIVES[] = {
    "align", "assert", "bank", "break", "charmap", "db", "def", "dl", "ds", "dw", "elif", "else",
    "endc", "endl", "endm", "endr", "endsection", "endu", "equ", "equs", "export", "fail", "for",
    "fragment", "hram", "if", "incbin", "include", "load", "macro", "newcharmap", "nextu", "oam",
    "opt", "popc", "popo", "pops", "print", "println", "purge", "pushc", "pusho", "pushs", "rb",
    "redef", "rept", "rl", "rom0", "romx", "rsreset", "rsset", "rw", "section", "setcharmap",
    "shift", "sram", "static_assert", "union", "vram", "warn", "wram0", "wramx",
};

static const IDEKeywords SM83_WORDS[] = {
    { SM83_INSTRUCTIONS, 0, UI_TOKEN_KEYWORD },   /* its count once filled (below) */
    WORDS(SM83_ALIASES, UI_TOKEN_KEYWORD),
    WORDS(SM83_REGISTERS, UI_TOKEN_REGISTER),
    WORDS(RGBDS_DIRECTIVES, UI_TOKEN_DIRECTIVE),
};

/* The table with the instructions' count, filled before the lexer reads it. */
static const IDEKeywords *sm83Words()
{
    static IDEKeywords words[CORE_ARRAY_COUNT(SM83_WORDS)];
    memcpy(words, SM83_WORDS, sizeof(words));
    words[0].count = SM83_FILLED ? SM83_INSTRUCTION_COUNT : 0;
    return words;
}

/* RGBDS's blocks. */
static const IDEFoldWord SM83_FOLD_WORDS[] = {
    { "if", 0, true }, { "endc", 0, false }, { "macro", 1, true }, { "endm", 1, false },
    { "rept", 2, true }, { "for", 2, true }, { "endr", 2, false }, { "load", 3, true },
    { "endl", 3, false }, { "union", 4, true }, { "endu", 4, false },
    { NULL, 0, false },
};

static const char SM83_OPERATORS[] = "+-*/%=<>&|^~(),[]!";

/* Numbers: $ hex, % binary, & octal, ` the Game Boy's pixels. */
static const IDELexerSpec SM83_SPEC = {
    ASM_COMMENTS, "/*", "*/", "\"'", '\\', 0, false, sm83Words(), CORE_ARRAY_COUNT(SM83_WORDS),
    "._", "$%&`", SM83_OPERATORS, true, false, false,
    NULL, NULL, NULL, false, false, false, true,
    NULL, NULL, NULL, SM83_FOLD_WORDS,
};

/* ---- 68000 assembly (GNU as, Motorola's syntax) -------------------------- */

/* The instructions are m68kisa's: each name, Bcc, DBcc and Scc by their conditions (with GNU
 * as's hs and lo, and dbra), alone and with each size (".b", ".w", ".l", ".s"); sorted once. */
enum { M68K_NAME_MAX = 12, M68K_WORD_MAX = 1024 };
static char        M68K_NAMES[M68K_WORD_MAX][M68K_NAME_MAX];
static const char *M68K_INSTRUCTIONS[M68K_WORD_MAX];
static size_t      M68K_INSTRUCTION_COUNT;

static void addM68kName(const char *prefix, const char *name)
{
    static const char *const SIZES[] = { "", ".b", ".w", ".l", ".s" };
    for (size_t i = 0; i < CORE_ARRAY_COUNT(SIZES) && M68K_INSTRUCTION_COUNT < M68K_WORD_MAX;
         i++) {
        char *out = M68K_NAMES[M68K_INSTRUCTION_COUNT];
        snprintf(out, M68K_NAME_MAX, "%s%s%s", prefix, name, SIZES[i]);
        M68K_INSTRUCTIONS[M68K_INSTRUCTION_COUNT++] = out;
    }
}

static int compareNames(const void *a, const void *b)
{
    return strcmp(*(const char *const *)a, *(const char *const *)b);
}

static bool fillM68kInstructions()
{
    static const char *const ALIASES[] = { "bhs", "blo", "dbhs", "dblo", "dbra", "shs", "slo" };
    for (int op = M68KISA_DC + 1; op < M68KISA_OP_COUNT; op++) {
        const char *prefix = op == M68KISA_BCC ? "b" : op == M68KISA_DBCC ? "db"
                           : op == M68KISA_SCC ? "s" : NULL;
        for (unsigned c = 0; prefix != NULL && c < 16; c++) {
            if (op != M68KISA_BCC || c >= 2) {   /* (bt and bf are bra and bsr) */
                addM68kName(prefix, m68kisa_condition_name(c));
            }
        }
        if (prefix == NULL) {
            addM68kName("", m68kisa_op_name((M68kIsaOp)op));
        }
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(ALIASES); i++) {
        addM68kName("", ALIASES[i]);
    }
    qsort(M68K_INSTRUCTIONS, M68K_INSTRUCTION_COUNT, sizeof(M68K_INSTRUCTIONS[0]),
          compareNames);
    return true;
}

static const bool M68K_FILLED = fillM68kInstructions();

static const char *const M68K_REGISTERS[] = {
    "%a0", "%a1", "%a2", "%a3", "%a4", "%a5", "%a6", "%a7", "%ccr", "%d0", "%d1", "%d2", "%d3",
    "%d4", "%d5", "%d6", "%d7", "%fp", "%pc", "%sp", "%sr", "%usp",
    "a0", "a1", "a2", "a3", "a4", "a5", "a6", "a7", "ccr", "d0", "d1", "d2", "d3", "d4", "d5",
    "d6", "d7", "fp", "pc", "sp", "sr", "usp",
};
/* GNU as's directives, and the Motorola ones it takes too (dc, ds, dcb). */
static const char *const GAS_DIRECTIVES[] = {
    ".align", ".ascii", ".asciz", ".balign", ".bss", ".byte", ".comm", ".data", ".else",
    ".elseif", ".end", ".endif", ".endm", ".endr", ".equ", ".equiv", ".even", ".extern", ".fill",
    ".global", ".globl", ".if", ".ifdef", ".ifndef", ".incbin", ".include", ".irp", ".lcomm",
    ".local", ".long", ".macro", ".org", ".p2align", ".rept", ".section", ".set", ".short",
    ".size", ".skip", ".space", ".string", ".text", ".type", ".weak", ".word",
    "dc", "dc.b", "dc.l", "dc.w", "dcb.b", "dcb.l", "dcb.w", "ds", "ds.b", "ds.l", "ds.w",
};

static const IDEKeywords M68K_WORDS[] = {
    { M68K_INSTRUCTIONS, 0, UI_TOKEN_KEYWORD },   /* its count once filled (below) */
    WORDS(M68K_REGISTERS, UI_TOKEN_REGISTER),
    WORDS(GAS_DIRECTIVES, UI_TOKEN_DIRECTIVE),
};

/* The table with the instructions' count, filled before the lexer reads it. */
static const IDEKeywords *m68kWords()
{
    static IDEKeywords words[CORE_ARRAY_COUNT(M68K_WORDS)];
    memcpy(words, M68K_WORDS, sizeof(words));
    words[0].count = M68K_FILLED ? M68K_INSTRUCTION_COUNT : 0;
    return words;
}

static const IDEFoldWord M68K_FOLD_WORDS[] = {
    { ".if", 0, true }, { ".ifdef", 0, true }, { ".ifndef", 0, true }, { ".endif", 0, false },
    { ".macro", 1, true }, { ".endm", 1, false }, { ".rept", 2, true }, { ".irp", 2, true },
    { ".endr", 2, false }, { "#if", 3, true }, { "#ifdef", 3, true }, { "#ifndef", 3, true },
    { "#endif", 3, false },
    { NULL, 0, false },
};

static const char M68K_OPERATORS[] = "+-*/%=<>&|^~(),#!";

/* Comments: C's (its preprocessor runs first: -x assembler-with-cpp, as SGDK assembles) and
 * GNU as's '*' in the first column; directives of the preprocessor. */
static const IDELexerSpec M68K_SPEC = {
    C_COMMENTS, "/*", "*/", "\"'", '\\', '#', false, m68kWords(), CORE_ARRAY_COUNT(M68K_WORDS),
    "._%", "$", M68K_OPERATORS, true, false, false,
    NULL, NULL, NULL, false, false, false, true,
    NULL, NULL, NULL, M68K_FOLD_WORDS, '*',
};

/* ---- DOS batch ------------------------------------------------------------- */

static const char *const BATCH_KEYWORDS[] = {
    "call", "defined", "do", "else", "equ", "errorlevel", "exist", "exit", "for", "geq", "goto",
    "gtr", "if", "in", "leq", "lss", "neq", "not", "shift",
};
static const char *const BATCH_COMMANDS[] = {
    "break", "cd", "chdir", "choice", "cls", "cmd", "command", "copy", "date", "del", "dir",
    "echo", "endlocal", "erase", "find", "md", "mkdir", "more", "move", "path", "pause",
    "prompt", "rd", "ren", "rename", "rmdir", "set", "setlocal", "sort", "start", "time",
    "title", "type", "ver", "vol", "xcopy",
};

static const IDEKeywords BATCH_WORDS[] = { WORDS(BATCH_KEYWORDS, UI_TOKEN_KEYWORD),
                                           WORDS(BATCH_COMMANDS, UI_TOKEN_DIRECTIVE) };

static const IDELexerSpec BATCH_SPEC = {
    NULL, NULL, NULL, "\"", 0, 0, false, BATCH_WORDS, CORE_ARRAY_COUNT(BATCH_WORDS),
    NULL, NULL, "@<>|&=()", false, true, false,
    NULL, NULL, NULL, false, false, false, false,
    NULL, NULL, "()", NULL,
};

/* ---- Configuration: INI (and CONFIG.SYS), JSON ----------------------------- */

static const char *const INI_COMMENTS[] = { ";", "#", NULL };

static const IDELexerSpec INI_SPEC = {
    INI_COMMENTS, NULL, NULL, "\"", 0, 0, false, NULL, 0, NULL, NULL, ",", false, false, true,
    NULL, NULL, NULL, false, false, false, false,
    NULL, NULL, NULL, NULL,
};

static const char *const JSON_KEYWORDS[] = {
    "false", "null", "true",
};

static const IDEKeywords JSON_WORDS[] = { WORDS(JSON_KEYWORDS, UI_TOKEN_KEYWORD) };

static const IDELexerSpec JSON_SPEC = {
    NULL, NULL, NULL, "\"", '\\', 0, true, JSON_WORDS, CORE_ARRAY_COUNT(JSON_WORDS),
    NULL, "-", "{}[]:,", false, false, false,
    NULL, NULL, NULL, false, false, false, false,
    NULL, NULL, "{}[]", NULL,
};

/* ---- Z51 (14-z51-language.md) -------------------------------------------------- */

static const char *const Z51_KEYWORDS[] = {
    "align", "asm", "bank", "bits", "break", "by", "const", "continue", "do", "else", "embed",
    "enum", "fall", "fn", "for", "if", "imm", "import", "in", "inline", "interrupt",
    "keeps", "loop", "mem", "memw", "repeat", "return", "sizeof", "struct", "type", "var",
    "when", "while",
};
static const char *const Z51_TYPES[] = {
    "bool", "byte", "fix", "sbyte", "sfix", "sword", "word",
};
static const char *const Z51_CONSTANTS[] = {
    "false", "null", "true",
};
static const IDEKeywords Z51_WORDS[] = { WORDS(Z51_KEYWORDS, UI_TOKEN_KEYWORD),
                                         WORDS(Z51_TYPES, UI_TOKEN_KEYWORD),
                                         WORDS(Z51_CONSTANTS, UI_TOKEN_CONSTANT) };
static const char *const Z51_TYPE_INTRODUCERS[] = { "bits", "enum", "struct", "type", NULL };
static const char Z51_OPERATORS[] = "+-*/%=<>!&|^~?:;,.()[]{}@";

/* asm { } blocks and asm fn bodies: Z80 assembly, the z80asm language's lexer */
static const UITextLexer *z80Lexer();

static const IDELexerSpec Z51_SPEC = {
    C_COMMENTS, "/*", "*/", "\"'", '\\', '#', true, Z51_WORDS, CORE_ARRAY_COUNT(Z51_WORDS),
    NULL, "$", Z51_OPERATORS, false, false, false,
    Z51_TYPE_INTRODUCERS, C_MEMBERS, NULL, true, true, false, true, "asm", z80Lexer,
    "{}", C_FOLD_WORDS,
};

/* ---- Registry -------------------------------------------------------------- */

IDELanguageService::~IDELanguageService()
{
}

/* What a language analyses. */
enum IDEAnalysisKind {
    IDE_ANALYSIS_NONE,
    IDE_ANALYSIS_C,       /* C and C++: IDECAnalysis */
    IDE_ANALYSIS_Z51,     /* Z51: IDEZ51Analysis, the compiler's own */
    IDE_ANALYSIS_ASM      /* x86, Z80 and 6502 assembly: IDEAsmAnalysis */
};

/* A language with a lexer driven by `spec` and, maybe, an analysis. */
class IDESpecLanguage : public IDELanguageService {
public:
    IDESpecLanguage(const char *id, const char *name, const char *patterns,
                    const IDELexerSpec *spec, IDEAnalysisKind analysis = IDE_ANALYSIS_NONE,
                    const IDEAsmScopes &scopes = IDE_ASM_DOT_LOCALS)
        : _id(id), _name(name), _patterns(patterns), _lexer(spec ? *spec : C_SPEC),
          _hasLexer(spec != NULL), _analysis(analysis), _scopes(scopes)
    {
    }
    virtual const char        *id() const { return _id; }
    virtual const char        *name() const { return _name; }
    virtual const char        *patterns() const { return _patterns; }
    virtual const UITextLexer *lexer() const { return _hasLexer ? &_lexer : NULL; }
    virtual const UITextFolder *folder() const
    {
        return _hasLexer && _lexer.folds() ? &_lexer : NULL;
    }
    virtual IDEDocumentAnalysis *createAnalysis() const
    {
        switch (_analysis) {
        case IDE_ANALYSIS_C: return new IDECAnalysis(_lexer);
        case IDE_ANALYSIS_Z51: return new IDEZ51Analysis(_lexer);
        case IDE_ANALYSIS_ASM: return new IDEAsmAnalysis(_lexer, _scopes);
        default: return NULL;
        }
    }

private:
    const char     *_id;
    const char     *_name;
    const char     *_patterns;
    IDESpecLexer    _lexer;
    bool            _hasLexer;
    IDEAnalysisKind _analysis;
    const IDEAsmScopes &_scopes;   /* an assembler's local labels and scopes */
};

static const IDESpecLanguage LANGUAGES[] = {
    IDESpecLanguage("text", "Plain text", "*.txt", NULL),
    IDESpecLanguage("c", "C", "*.c;*.h", &C_SPEC, IDE_ANALYSIS_C),
    IDESpecLanguage("cpp", "C++", "*.cpp;*.cc;*.cxx;*.hpp;*.hh;*.hxx", &CPP_SPEC,
                    IDE_ANALYSIS_C),
    IDESpecLanguage("x86asm", "x86 assembly", "*.nasm", &X86_SPEC, IDE_ANALYSIS_ASM),
    IDESpecLanguage("z80asm", "Z80 assembly", "*.z80;*.a80;*.z80asm", &Z80_SPEC,
                    IDE_ANALYSIS_ASM),
    IDESpecLanguage("6502asm", "6502 assembly", "*.a65", &M6502_SPEC, IDE_ANALYSIS_ASM,
                    IDE_ASM_6502),
    IDESpecLanguage("65816asm", "65816 assembly", "*.a816", &W65816_SPEC, IDE_ANALYSIS_ASM,
                    IDE_ASM_6502),
    IDESpecLanguage("68kasm", "68000 assembly", "*.a68;*.68k", &M68K_SPEC, IDE_ANALYSIS_ASM),
    IDESpecLanguage("sm83asm", "SM83 assembly", "*.sm83;*.gbasm", &SM83_SPEC, IDE_ANALYSIS_ASM),
    IDESpecLanguage("z51", "Z51", "*.z51", &Z51_SPEC, IDE_ANALYSIS_Z51),
    IDESpecLanguage("batch", "DOS batch", "*.bat;*.cmd", &BATCH_SPEC),
    IDESpecLanguage("ini", "INI", "*.ini;*.cfg;config.sys", &INI_SPEC),
    IDESpecLanguage("json", "JSON", "*.json", &JSON_SPEC),
};

static const UITextLexer *z80Lexer()
{
    return IDELanguages::byId("z80asm")->lexer();
}

int IDELanguages::count()
{
    return (int)CORE_ARRAY_COUNT(LANGUAGES);
}

const IDELanguageService &IDELanguages::at(int index)
{
    return LANGUAGES[index];
}

const IDELanguageService *IDELanguages::byId(const char *id)
{
    int i;
    for (i = 0; id && i < count(); i++) {
        if (strcmp(LANGUAGES[i].id(), id) == 0) {
            return &LANGUAGES[i];
        }
    }
    return NULL;
}

/* The files of any CPU's assembler: the language of the platform's CPU (see the header). */
static const char ASSEMBLY_PATTERNS[] = "*.asm;*.inc;*.s";
static const char DEFAULT_ASSEMBLY[] = "x86asm";

void IDELanguages::allPatterns(CoreStrBuf *out)
{
    core_strbuf_append_cstr(out, ASSEMBLY_PATTERNS);
    for (int i = 0; i < count(); i++) {
        core_strbuf_append_char(out, ';');
        core_strbuf_append_cstr(out, LANGUAGES[i].patterns());
    }
}

/* Whether one of the ';'-separated `patterns` takes `name`, ignoring case. */
static bool matches(const char *patterns, CoreStr name)
{
    const char *p = patterns;
    while (*p) {
        const char *end = strchr(p, ';');
        size_t      n = end ? (size_t)(end - p) : strlen(p);
        if (core_path_match(core_str_make(p, n), name, true)) {
            return true;
        }
        p += n + (end != NULL);
    }
    return false;
}

const IDELanguageService &IDELanguages::forFile(const char *path, const char *assembly)
{
    CoreStr name = core_path_filename(core_str_from_cstr(path));

    if (matches(ASSEMBLY_PATTERNS, name)) {
        const IDELanguageService *cpu = byId(assembly);
        return cpu ? *cpu : *byId(DEFAULT_ASSEMBLY);
    }
    for (int i = 1; i < count(); i++) {
        if (matches(LANGUAGES[i].patterns(), name)) {
            return LANGUAGES[i];
        }
    }
    return plainText();
}
