/*
 * ide/lang/IDELanguages.h - The languages of the editor and their services
 * (04 §3, §4): each one has an id, a name, the files it is for, and the
 * services the editor asks of it: its lexer, which colors the text (one
 * lexer driven by descriptors, IDESpecLexer), and for C and C++ the
 * analysis of what names mean (IDECAnalysis, D-046), which also
 * completes, documents and finds the declarations of names (D-047), and
 * the blocks that fold (its lexer's, D-119); diagnostics join this
 * interface with the phase that makes them.
 *
 * Languages now: plain text, C, C++, x86 assembly (NASM and MASM syntax),
 * Z80 assembly (SjASMPlus, z88dk), 6502 assembly (asm6f, ca65, MADS; its
 * instructions m6502isa's), Z51 (its analysis by its own compiler,
 * IDEZ51Analysis), DOS batch, INI (also CONFIG.SYS) and JSON. BASIC comes
 * with its phase.
 *
 * Choosing by file name: the patterns of each language ("*.c;*.h"),
 * ignoring case. The files any assembler takes (*.asm, *.inc, *.s) are in
 * the assembly of the CPU of the platform that builds them (D-041; the
 * caller gives it: IDEHeaders::languageOf), x86 without one; a CPU's own
 * extension (*.z80, *.a65, *.nasm) is that CPU's anywhere. The user may
 * choose another language for a document.
 *
 * Ownership: the languages are static. Thread-safety: read-only.
 */
#ifndef IDE_LANG_LANGUAGES_H
#define IDE_LANG_LANGUAGES_H

#include "ide/lang/IDECAnalysis.h"

class IDELanguageService {
public:
    virtual ~IDELanguageService();
    virtual const char        *id() const = 0;      /* "c", "z80asm"... */
    virtual const char        *name() const = 0;    /* "C", "Z80 assembly"... */
    /* The files it is for: ';'-separated patterns. */
    virtual const char        *patterns() const = 0;
    /* What colors its text; NULL for plain text. */
    virtual const UITextLexer *lexer() const = 0;
    /* What finds the blocks that fold (D-119): brackets, block comments, directives; NULL
     * for a language without them. */
    virtual const UITextFolder *folder() const = 0;
    /* A new analysis of what names mean in a document (the caller owns
     * it); NULL for a language without one. */
    virtual IDEDocumentAnalysis *createAnalysis() const = 0;
};

class IDELanguages {
public:
    static int                       count();
    static const IDELanguageService &at(int index);
    /* By id; NULL if none. */
    static const IDELanguageService *byId(const char *id);
    /* The language for a file's name, `assembly` the language id of its platform's assembly
     * ("z80asm"; NULL or unknown: x86); plain text when none matches. */
    static const IDELanguageService &forFile(const char *path, const char *assembly = NULL);
    static const IDELanguageService &plainText() { return at(0); }
    /* Every language's patterns, ';' between ("*.txt;*.c;*.h;..."): the Open dialog's
     * sources, appended to `out`. */
    static void allPatterns(CoreStrBuf *out);
};

#endif /* IDE_LANG_LANGUAGES_H */
