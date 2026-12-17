/*
 * ide/lang/IDEZ51Analysis.h - What the names of a Z51 file mean (04 §4, 14
 * step 5.4), told by Z51's own compiler (z51_analyze_file): the editor and
 * the compiler never disagree.
 *
 * The document's text is given to the compiler as the file's (unsaved
 * edits included); the modules it imports are read from disk, looked for
 * beside it and in the directories the IDE gives for it (IDEHeaders'
 * provider: the toolchain's library and the project's include
 * directories). The compiler is given the options the build gives z51
 * for the document (IDEBuildContext::compileArguments read by
 * z51_options_parse): the active configuration's defines, optimization
 * mode, org and machine, so the names under #if, the problems and the
 * T-states are those of the program the build makes.
 *
 * Every name the compiler reports becomes a definition of the index of its
 * file (IDEFileIndex): the document's own, and one index
 * per imported module, so IDEAssist completes, documents, finds
 * declarations and follows chains ("ship->pos.x") as for C.
 *
 * Kinds: functions, types (struct, enum, bits, type), constants and enum
 * values, globals, fields, parameters and locals (each with the lines
 * where it is seen). Inactive code: the lines the compiler's preprocessor
 * leaves out (z51_line_inactive), with the build's defines.
 *
 * Inline expansions (inserts(), D-121): the text each #include and embed of
 * the document puts in, as the compiler read it (a command's output
 * included); an embed's when it is text. A message in a file an #include
 * put in (itself or through another's) is a problem of that #include
 * ("part.inc:2: ...") and of its line in the text it opens; a name it
 * declares is declared at that #include, at its line in that text
 * (IDEDefinition::inserted), as a command's output's.
 *
 * Problems (problems()): the errors and warnings the compiler finds
 * reading and checking the program (syntax, names, types), each on the
 * name (or the character) at its column, the whole line for a message
 * without one; those of code generation come with the annotation.
 *
 * A file without main is a module opened alone (z51_allow_module): no
 * error for it, and every function of it is compiled for the margin.
 *
 * The T-states margin (lineNotes, annotate()): the program compiled in
 * memory, each line of the document with code noted with its T-states
 * ("27", or "27/32": jumps not taken and taken, z51_line_costs); the
 * editor asks for it after a longer pause than for the names. Compiling
 * adds to the problems what only it finds: code generation's messages and
 * what an imm parameter costs (a warning when it is slower, information
 * otherwise; D-071); they stay until the next annotation, but on a line
 * edited or moved since (its text changed), as the margin's notes.
 *
 * Limits: the whole program is read again on each analysis (some 4.5 us
 * a line on the development machine) and compiled again on each
 * annotation (some 35 us a line), on the UI thread; the margin is empty
 * while the program does not compile; between annotations a line edited
 * or moved loses its note (each analysis compares the lines' text); its T-states are without
 * contention; messages about other files (an imported module's; those of
 * a file the document's #include put in show at it, D-121) are not
 * shown in the document; asm { } blocks are not analysed as Z80 assembly.
 * Ownership: owns its indexes. Thread-safety: UI thread only.
 */
#ifndef IDE_LANG_Z51_ANALYSIS_H
#define IDE_LANG_Z51_ANALYSIS_H

#include "ide/lang/IDEDocumentAnalysis.h"

class IDEZ51Analysis : public IDEIndexedAnalysis {
public:
    explicit IDEZ51Analysis(const IDESpecLexer &lexer);
    virtual ~IDEZ51Analysis();

    virtual void analyze(const CoreStr *lines, int count, const char *file,
                         IDEHeaders *headers);
    virtual void annotate(const CoreStr *lines, int count, const char *file,
                          IDEHeaders *headers);
    virtual UITokenKind nameKind(int line, CoreStr name, UITokenKind guess) const;
    virtual bool        inactiveLine(int line) const;
    virtual const IDEFileIndex &index() const { return _index; }

    virtual const IDESpecLexer &lexer() const { return _lexer; }
    /* import "module" (a .z51), import asm "file", #include "file" */
    virtual const IDEIncludeSyntax *includeSyntax() const;
    virtual int                 includedCount() const { return (int)_imported.count; }
    virtual const IDEFileIndex &included(int i) const
    {
        return **CORE_ARRAY_AT(&_imported, IDEFileIndex *, (size_t)i);
    }
    virtual int  functionAt(int line) const;
    virtual int  functionDef(int function) const;
    virtual void localsAt(int line, CoreArray *out) const;
    virtual const UICodeEditor::LineNotes *lineNotes() const { return &_costs; }
    virtual const UICodeEditor::LineProblems *problems() const { return &_problems; }
    virtual const UICodeEditor::LineInserts *inserts() const { return &_inserts; }

private:
    /* Each line's T-states, as notes of the editor's gutter. */
    class Costs : public UICodeEditor::LineNotes {
    public:
        Costs();
        ~Costs();
        void         clear();
        /* `line`'s T-states; `text` the line they were found on. */
        void         set(int line, CoreStr text, int lo, int hi);
        /* The notes of lines no longer as they were (edited, moved) dropped. */
        void         dropChanged(const CoreStr *lines, int count);
        /* The machine the program is compiled for, which the tooltips speak of. */
        void         setFamily(int family) { _family = family; }
        virtual int  noteChars() const { return _chars; }
        virtual bool lineNote(int line, char *out, size_t size) const;
        virtual bool noteTip(int line, UIString *out) const;

    private:
        CoreArray _lines; /* Cost, by line */
        int       _chars;
        int       _family; /* Z51Family */
    };
    /* The compiler's messages in the document, by line and column. */
    class Problems : public UICodeEditor::LineProblems {
    public:
        Problems();
        ~Problems();
        /* Those of the reading and checking (analyze), or those only compiling found
         * (`compiled`: annotate). */
        void clear(bool compiled);
        /* A message about bytes [begin, end) of `line` (from 0), whose text is `source`;
         * sort() after the last. */
        void add(int line, CoreStr source, int begin, int end, UIProblemSeverity severity,
                 const char *text, bool compiled);
        /* Those compiling found on lines no longer as they were (edited, moved) dropped. */
        void dropChanged(const CoreStr *lines, int count);
        /* Whether `text` is a message of `line` already. */
        bool has(int line, const char *text) const;
        void sort();
        virtual int                   problemCount(int line) const;
        virtual UICodeEditor::Problem problem(int line, int i) const;

    private:
        CoreArray _entries; /* ProblemEntry */
        int       first(int line) const;
    };
    /* What the document's #include and embed put in (D-121): a copy of each text, with its
     * line's, by line; an embed's only when it is text (no control bytes but blanks). The
     * problems in those texts' lines, as Problems keeps the document's. */
    class Inserts : public UICodeEditor::LineInserts {
    public:
        Inserts();
        ~Inserts();
        /* The texts, and the problems of reading and checking. */
        void clear();
        /* Those of reading and checking, or (`compiled`) those only compiling found. */
        void clearProblems(bool compiled);
        /* Called by line. */
        void add(int line, CoreStr lineText, CoreStr text, bool source);
        /* A message at 1-based `col` of line `index` of `line`'s text (none: the whole line). */
        void addProblem(int line, int index, int col, UIProblemSeverity severity,
                        const char *text, bool compiled);
        virtual bool lineInsert(int line, CoreStr lineText, CoreStr *text, bool *source) const;
        virtual int  insertProblemCount(int line, int index) const;
        virtual UICodeEditor::Problem insertProblem(int line, int index, int i) const;

    private:
        CoreArray _entries;  /* InsertEntry */
        CoreArray _problems; /* InsertProblem, by line, index and begin */
        int find(int line) const;
    };
    struct Function {
        int def;        /* in the document's index */
        int from, to;   /* its body's lines, from 0 */
    };
    const IDESpecLexer &_lexer;
    IDEFileIndex        _index;
    CoreArray           _imported;    /* IDEFileIndex *, owned: one per imported file */
    CoreArray           _functions;   /* Function */
    CoreArray           _inactive;    /* bool, by line: left out by the preprocessor */
    Costs               _costs;
    Problems            _problems;
    Inserts             _inserts;

    void clear();
    void findInserts(const struct Z51 *r, int doc, const CoreStr *lines, int count);
    /* The messages of `r` in the document `path`, and those in the files its #include put in
     * at those #include and in their texts (`compiled`: only those compiling adds). */
    void addProblems(const struct Z51 *r, const CoreStr *lines, int count, const char *path,
                     bool compiled);
    IDEZ51Analysis(const IDEZ51Analysis &);
    IDEZ51Analysis &operator=(const IDEZ51Analysis &);
};

#endif /* IDE_LANG_Z51_ANALYSIS_H */
