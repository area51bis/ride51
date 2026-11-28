/*
 * ide/lang/IDELanguages.h - The languages of the editor and their services
 * (04 §3, §4): each one has an id, a name, the files it is for, and the
 * services the editor asks of it: its lexer, which colours the text (one
 * lexer driven by descriptors, IDESpecLexer), and for C and C++ the
 * analysis of what names mean (IDECAnalysis, D-046), which also
 * completes, documents and finds the declarations of names (D-047);
 * folds and diagnostics join this interface with the phases that make
 * them.
 *
 * Languages now: plain text, C, C++, x86 assembly (NASM and MASM syntax),
 * Z80 assembly (SjASMPlus, z88dk), Z51 (its analysis by its own compiler,
 * IDEZ51Analysis), DOS batch, INI (also CONFIG.SYS) and JSON. BASIC comes
 * with its phase.
 *
 * Choosing by file name: the patterns of each language ("*.c;*.h"),
 * ignoring case; ".asm" and ".inc" are x86 until a project's toolchain can
 * say otherwise (the user may choose another language for a document).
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
    /* What colours its text; NULL for plain text. */
    virtual const UITextLexer *lexer() const = 0;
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
    /* The language for a file's name; plain text when none matches. */
    static const IDELanguageService &forFile(const char *path);
    static const IDELanguageService &plainText() { return at(0); }
};

#endif /* IDE_LANG_LANGUAGES_H */
