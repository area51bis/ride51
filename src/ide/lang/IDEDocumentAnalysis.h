/*
 * ide/lang/IDEDocumentAnalysis.h - What a language service tells the
 * editor about a document's names (04 §3, D-046, D-047): the interface of
 * the analyses (C and C++'s IDECAnalysis, Z51's IDEZ51Analysis), and of
 * those answered from indexes of definitions, which IDEAssist completes,
 * documents and finds declarations for.
 *
 * Ownership: an analysis owns its indexes; answers refer to them.
 * Thread-safety: analyze() on one thread at a time; the rest reads only.
 */
#ifndef IDE_LANG_DOCUMENT_ANALYSIS_H
#define IDE_LANG_DOCUMENT_ANALYSIS_H

#include "ide/lang/IDEFileIndex.h"
#include "ide/lang/IDESpecLexer.h"
#include "ui/UITooltipContent.h"
#include "ui/text/UICompletions.h"
#include "ui/text/UITextNames.h"
#include "ui/widgets/UICodeEditor.h"

class IDEHeaders;

/* Where the user asks something of the analysis: a place in a line of
 * the document, and that line's tokens as the editor lexed it. */
struct IDEAssistPoint {
    int            line;
    int            column;   /* in bytes */
    CoreStr        text;     /* the whole line */
    const UIToken *tokens;
    int            tokenCount;
};

/* How a language brings a file in (C's #include, Z51's import, an assembler's include): the
 * directive's words (any case; a '#' or '%' before one is part of it), NULL-ended, and the
 * extension a name without one takes (Z51's modules: ".z51"; NULL: none). The file's name is
 * the string after the directive, or (an assembler's) the word after it. */
struct IDEIncludeSyntax {
    const char *const *words;
    const char        *extension;
};

/* The analysis of a document, as a language service gives it. */
class IDEDocumentAnalysis : public UITextNames {
public:
    /* Its language's includes; NULL: none. */
    virtual const IDEIncludeSyntax *includeSyntax() const { return NULL; }
    /* The file the include at `at` (on its directive or its name) brings in, looked for as the
     * build looks (IDEHeaders::find: beside `file`, then the build's directories; `headers` may
     * be NULL); false when `at` is on none or the file is not found. */
    bool includeAt(const IDEAssistPoint &at, const char *file, const IDEHeaders *headers,
                   UIString *path) const;
    /* The include of the line `at` is on, as C writes it ("\"name\"" or "<name>", the
     * extension added): only when `at` is on it (from its directive to its name's end), or
     * anywhere on the line (`anywhere`, reading a file's includes); false: none. */
    bool includeWritten(const IDEAssistPoint &at, bool anywhere, UIString *written) const;

    /* Analyses `count` lines of `file` (absolute; empty for a new
     * document); `headers` (may be NULL) gives what its includes say. */
    virtual void analyze(const CoreStr *lines, int count, const char *file,
                         IDEHeaders *headers) = 0;

    /* The file's own declarations, sealed. */
    virtual const IDEFileIndex &index() const = 0;
    /* What may complete the word that ends at `at`. */
    virtual void complete(const IDEAssistPoint &at, UICompletions *out) const = 0;
    /* The declarations of the name at `at` (IDESymbolRef), the most
     * relevant first: what that name refers to there. */
    virtual void declarationsAt(const IDEAssistPoint &at, CoreArray *out) const = 0;
    /* What documents the name at `at`: its declaration (code), its
     * documentation (text), where it is (footer); false when it names
     * nothing known. */
    virtual bool describeAt(const IDEAssistPoint &at, UITooltipContent *out) const = 0;
    /* The signature of the call whose arguments hold `at`, the parameter
     * there emphasized; its '(' at byte `*open` of the line. */
    virtual bool signatureAt(const IDEAssistPoint &at, UITooltipContent *out,
                             int *open) const = 0;
    /* The call whose arguments hold `at`, known or not: its name, the ',' before `at` at its
     * depth, its '(' at byte `*open`; false: none (by default). */
    virtual bool callAt(const IDEAssistPoint &at, CoreStr *name, int *commas, int *open) const
    {
        (void)at, (void)name, (void)commas, (void)open;
        return false;
    }
    /* Makes the notes of the document's lines (lineNotes), slower than analyze(): the editor
     * asks once the text has been still a while, never for completion (Z51: the program
     * compiled for each line's T-states). Nothing by default. */
    virtual void annotate(const CoreStr *lines, int count, const char *file,
                          IDEHeaders *headers)
    {
        (void)lines, (void)count, (void)file, (void)headers;
    }
    /* Notes of the document's lines for the editor's gutter (Z51: each line's T-states); NULL:
     * none. Valid until the next annotate(). */
    virtual const UICodeEditor::LineNotes *lineNotes() const { return NULL; }
    /* The problems found in the document's lines (04 §3's diagnostics(): the errors and
     * warnings Z51's compiler finds reading and checking it); NULL: none. Valid until the next
     * analyze(). */
    virtual const UICodeEditor::LineProblems *problems() const { return NULL; }
    /* What the document's lines put in (D-121: Z51's #include and embed), opened in the editor
     * on demand; NULL: none. Valid until the next analyze(). */
    virtual const UICodeEditor::LineInserts *inserts() const { return NULL; }
    /* The definitions named `name` in the other sources built with `file` (C's: those with a
     * body, IDEHeaders::definitions; an assembler's: what is not a local label), appended to
     * `out` (IDESymbolRef). None by default. */
    virtual void definitionsElsewhere(CoreStr name, const char *file, IDEHeaders *headers,
                                      CoreArray *out) const
    {
        (void)name, (void)file, (void)headers, (void)out;
    }
    /* The indexes of the sources built with `file` (its own too, `withFile`), of what they
     * include and of the headers read (IDEHeaders::indexes), appended to `out`
     * (const IDEFileIndex *). None by default. */
    virtual void projectIndexes(const char *file, IDEHeaders *headers, bool withFile,
                                CoreArray *out) const
    {
        (void)file, (void)headers, (void)withFile, (void)out;
    }
};

/* An analysis answered from indexes of definitions: the document's own and those of the files it
 * brings in (C's includes, Z51's imports), with the functions and locals seen on each line;
 * IDEAssist completes, documents and finds declarations for any of them. */
class IDEIndexedAnalysis : public IDEDocumentAnalysis {
public:
    /* The lexer of its language (its keywords are offered by completion). */
    virtual const IDESpecLexer &lexer() const = 0;
    /* The indexes of the files it brings in, to any depth. */
    virtual int                 includedCount() const = 0;
    virtual const IDEFileIndex &included(int i) const = 0;
    /* The function whose body holds `line`, or -1; its definition. */
    virtual int                 functionAt(int line) const = 0;
    virtual int                 functionDef(int function) const = 0;
    /* The parameters and locals seen on `line` (definitions, int), the
     * nearest declaration first. */
    virtual void                localsAt(int line, CoreArray *out) const = 0;

    virtual void complete(const IDEAssistPoint &at, UICompletions *out) const;
    virtual void declarationsAt(const IDEAssistPoint &at, CoreArray *out) const;
    virtual bool describeAt(const IDEAssistPoint &at, UITooltipContent *out) const;
    virtual bool signatureAt(const IDEAssistPoint &at, UITooltipContent *out, int *open) const;
    virtual bool callAt(const IDEAssistPoint &at, CoreStr *name, int *commas, int *open) const;
    virtual void definitionsElsewhere(CoreStr name, const char *file, IDEHeaders *headers,
                                      CoreArray *out) const;
    virtual void projectIndexes(const char *file, IDEHeaders *headers, bool withFile,
                                CoreArray *out) const;
};

#endif /* IDE_LANG_DOCUMENT_ANALYSIS_H */
