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

static const IDELexerSpec C_SPEC = {
    C_COMMENTS, "/*", "*/", "\"'", '\\', '#', true, C_WORDS, CORE_ARRAY_COUNT(C_WORDS),
    NULL, NULL, C_OPERATORS, false, false, false,
    C_TYPE_INTRODUCERS, C_MEMBERS, "_t", true, true, true, true,
    NULL, NULL,
};

static const IDELexerSpec CPP_SPEC = {
    C_COMMENTS, "/*", "*/", "\"'", '\\', '#', true, CPP_WORDS, CORE_ARRAY_COUNT(CPP_WORDS),
    NULL, NULL, C_OPERATORS, false, false, false,
    CPP_TYPE_INTRODUCERS, C_MEMBERS, "_t", true, true, true, true,
    NULL, NULL,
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

static const IDELexerSpec X86_SPEC = {
    ASM_COMMENTS, NULL, NULL, "\"'`", 0, 0, false, X86_WORDS, CORE_ARRAY_COUNT(X86_WORDS),
    ".%@?$", "$", ASM_OPERATORS, true, false, false,
    NULL, NULL, NULL, false, false, false, true,
    NULL, NULL,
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

static const IDELexerSpec Z80_SPEC = {
    ASM_COMMENTS, NULL, NULL, "\"'", 0, 0, false, Z80_WORDS, CORE_ARRAY_COUNT(Z80_WORDS),
    "._@'", "$#%", ASM_OPERATORS, true, false, false,
    NULL, NULL, NULL, false, false, false, true,
    NULL, NULL,
};

/* ---- 6502 assembly (asm6f, ca65) ----------------------------------------- */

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
static const char *const M6502_DIRECTIVES[] = {
    ".addr", ".align", ".asciiz", ".assert", ".bankbytes", ".bss", ".byt", ".byte", ".charmap",
    ".code", ".data", ".dbyt", ".define", ".dword", ".else", ".elseif", ".endenum", ".endif",
    ".endmac", ".endmacro", ".endproc", ".endrep", ".endrepeat", ".endscope", ".endstruct",
    ".endunion", ".enum", ".error", ".export", ".exportzp", ".faraddr", ".fatal", ".feature",
    ".global", ".globalzp", ".hibyte", ".hibytes", ".if", ".ifblank", ".ifdef", ".ifnblank",
    ".ifndef", ".import", ".importzp", ".incbin", ".include", ".lobyte", ".lobytes", ".local",
    ".mac", ".macpack", ".macro", ".org", ".out", ".p02", ".proc", ".repeat", ".res", ".rodata",
    ".scope", ".segment", ".setcpu", ".sizeof", ".struct", ".tag", ".undef", ".undefine", ".union",
    ".warning", ".word", ".zeropage", "align", "base", "bin", "byte", "db", "dc.b", "dc.w", "dcb",
    "dcw", "dh", "dl", "ds.b", "ds.w", "dsb", "dsw", "dw", "else", "elseif", "ende", "endif",
    "endinl", "endm", "endr", "enum", "equ", "error", "fillvalue", "hex", "hunstable", "if",
    "ifdef", "ifndef", "ignorenl", "incbin", "include", "incsrc", "ineschr", "inesmap", "inesmir",
    "inesprg", "macro", "nes2bram", "nes2chrbram", "nes2chrram", "nes2prgram", "nes2sub", "nes2tv",
    "nes2vs", "org", "pad", "rept", "unstable", "word",
};

static const IDEKeywords M6502_WORDS[] = {
    { M6502_INSTRUCTIONS, M6502ISA_OP_COUNT, UI_TOKEN_KEYWORD },
    WORDS(M6502_ALIASES, UI_TOKEN_KEYWORD),
    WORDS(M6502_REGISTERS, UI_TOKEN_REGISTER),
    WORDS(M6502_DIRECTIVES, UI_TOKEN_DIRECTIVE),
};
static const char M6502_OPERATORS[] = "+-*/%=<>&|^~(),[]#!";

static const IDELexerSpec M6502_SPEC = {
    ASM_COMMENTS, NULL, NULL, "\"'", 0, 0, false, M6502_WORDS, CORE_ARRAY_COUNT(M6502_WORDS),
    "._@", "$%", M6502_OPERATORS, true, false, false,
    NULL, NULL, NULL, false, false, false, true,
    NULL, NULL,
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
    NULL, NULL,
};

/* ---- Configuration: INI (and CONFIG.SYS), JSON ----------------------------- */

static const char *const INI_COMMENTS[] = { ";", "#", NULL };

static const IDELexerSpec INI_SPEC = {
    INI_COMMENTS, NULL, NULL, "\"", 0, 0, false, NULL, 0, NULL, NULL, ",", false, false, true,
    NULL, NULL, NULL, false, false, false, false,
    NULL, NULL,
};

static const char *const JSON_KEYWORDS[] = {
    "false", "null", "true",
};

static const IDEKeywords JSON_WORDS[] = { WORDS(JSON_KEYWORDS, UI_TOKEN_KEYWORD) };

static const IDELexerSpec JSON_SPEC = {
    NULL, NULL, NULL, "\"", '\\', 0, true, JSON_WORDS, CORE_ARRAY_COUNT(JSON_WORDS),
    NULL, "-", "{}[]:,", false, false, false,
    NULL, NULL, NULL, false, false, false, false,
    NULL, NULL,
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
