/*
 * ide/lang/IDEAsmAnalysis.h - What the names of an assembler's file mean
 * (04 §3, D-047): x86 (NASM, JWasm and WASM's MASM syntax), Z80
 * (SjASMPlus, z88dk's z80asm) and 6502 (asm6f, ca65, MADS). The file's labels, constants,
 * macros and structures, and those of the files it includes, kept in indexes
 * (IDEFileIndex), so IDEAssist completes them (with the instructions,
 * registers and directives), documents them and finds their declarations
 * as for C; the editor colors them (nameKind).
 *
 * What declares a name, by the shape of the line, the same table for every
 * assembler (a word of one never names something in another):
 *   name:  or a name in column 0          a label ("start:", "loop")
 *   .name (a label starting with the      a local label: of the label above
 *   language's IDEAsmScopes.local: '@'    it, seen until the next one
 *   in 6502 assembly)
 *   name equ value, name = value          a constant (also "defl")
 *   %define name value, %xdefine,         a constant
 *   %assign, DEFINE name value,
 *   .define name value, DEFC name = value
 *   %macro name n, MACRO name args,       a macro
 *   .macro name args, name MACRO args
 *   name PROC                             a procedure (a label)
 *   .proc name ... .endproc,              a label, and a scope: the labels
 *   .scope name ... .endscope (ca65)      in it are its own, seen in it
 *   STRUC name, STRUCT name, name STRUC   a structure (.struct name)
 * Documentation: the ';' comment lines right above the name (no blank line
 * between), else the comment after it on its line.
 * Includes (includeSyntax: %include, include, INCLUDE name): the files
 * they name are read from disk (beside the file, then the build's include
 * directories, IDEHeaders::find), to any depth (at most MAX_DEPTH), each
 * read again only when it changed. The build's other sources in the same
 * language (and what they include) are read so too, kept by IDEHeaders
 * (sourceIndexes): Go to symbol finds their names, Go to declaration the
 * labels, constants and macros they declare.
 *
 * Limits: no preprocessing or macro expansion (every branch of %if is
 * read); a local label is found by its own name (".loop"), not by its full
 * one ("main.loop"), a scope's label not by its scope's ("clear::loop");
 * z88dk's ".name" labels are read as SjASMPlus' local ones; MASM's names
 * are read with their case.
 * Ownership: owns its indexes and those of the files included.
 * Thread-safety: UI thread only.
 */
#ifndef IDE_LANG_ASM_ANALYSIS_H
#define IDE_LANG_ASM_ANALYSIS_H

#include "ide/lang/IDEDocumentAnalysis.h"
#include "ide/lang/IDEHeaders.h"
#include "ui/UIStringList.h"

/* What an assembler's language writes for its local labels and scopes. */
struct IDEAsmScopes {
    char               local;   /* a local label's first character ('.', '@') */
    const char *const *open;    /* directives that open a scope, its name after (".proc") */
    const char *const *close;   /* ... and close it (".endproc"); both NULL-ended */
};

extern const IDEAsmScopes IDE_ASM_DOT_LOCALS;   /* x86's, the Z80's: ".loop" */
extern const IDEAsmScopes IDE_ASM_6502;         /* asm6f's, ca65's, MADS's: "@loop", .proc */

class IDEAsmAnalysis : public IDEIndexedAnalysis, public IDESourceReader {
public:
    enum { MAX_DEPTH = 8 };

    explicit IDEAsmAnalysis(const IDESpecLexer   &lexer,
                            const IDEAsmScopes &scopes = IDE_ASM_DOT_LOCALS);
    virtual ~IDEAsmAnalysis();

    virtual void analyze(const CoreStr *lines, int count, const char *file,
                         IDEHeaders *headers);
    virtual UITokenKind nameKind(int line, CoreStr name, UITokenKind guess) const;
    virtual const IDEFileIndex &index() const { return _index; }
    virtual const IDEIncludeSyntax *includeSyntax() const;

    virtual const IDESpecLexer &lexer() const { return _lexer; }
    virtual int                 includedCount() const { return (int)_included.count; }
    virtual const IDEFileIndex &included(int i) const;
    virtual int  functionAt(int line) const;
    virtual int  functionDef(int function) const;
    virtual void localsAt(int line, CoreArray *out) const;
    virtual const IDESpecLexer &sourceLexer() const { return _lexer; }
    virtual void readSource(const CoreStr *lines, int count, IDEFileIndex *index,
                            UIStringList *includes) const
    {
        read(lines, count, index, includes);
    }
    /* What the build's other sources in its language declare (not their local labels). */
    virtual void definitionsElsewhere(CoreStr name, const char *file, IDEHeaders *headers,
                                      CoreArray *out) const;
    virtual void projectIndexes(const char *file, IDEHeaders *headers, bool withFile,
                                CoreArray *out) const;

private:
    struct File;

    const IDESpecLexer &_lexer;
    const IDEAsmScopes &_scopes;
    IDEFileIndex        _index;
    UIStringList        _includes;   /* what the document includes, as C writes it */
    CoreArray           _files;      /* File *: every file read, kept while unchanged */
    CoreArray           _included;   /* const IDEFileIndex *: those this document includes */

    /* The definitions of `count` lines into `index`, the includes into `includes`. */
    void read(const CoreStr *lines, int count, IDEFileIndex *index,
              UIStringList *includes) const;
    /* The file at `path`, read again if it changed; NULL when it cannot be read. */
    File *load(const char *path);
    /* The files `includes` names from `from`, and theirs, into _included. */
    void gather(const char *from, const UIStringList &includes, IDEHeaders *headers,
                int depth);

    IDEAsmAnalysis(const IDEAsmAnalysis &);
    IDEAsmAnalysis &operator=(const IDEAsmAnalysis &);
};

#endif /* IDE_LANG_ASM_ANALYSIS_H */
