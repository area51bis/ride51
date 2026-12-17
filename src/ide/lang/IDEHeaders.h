/*
 * ide/lang/IDEHeaders.h - The files a source includes, and what they
 * declare (D-046): where "#include <stdio.h>" and "#include \"game.h\""
 * are, and the symbols each one (and what it includes) gives the file
 * that includes it.
 *
 * A quoted name is looked for beside the file that includes it, then in
 * the include directories, then in the directories above the file (a
 * tree that includes from its root, "emu/dos/dos.h" built with -Isrc,
 * needs no project to be understood); a name in <> only in the include
 * directories.
 * The include directories come from the IDE (IDEBuildContext): those
 * of the toolchain that would build the file (Open Watcom's "h").
 *
 * Each header is read and analysed once (IDECAnalysis) and kept, its
 * symbols and the index of its declarations (IDEFileIndex, D-047); it is
 * read again when its modification time changes (its index then changes
 * in place: an index given out stays valid while this object lives). Includes are followed
 * to any depth, each file once per collection.
 *
 * Limits: no preprocessing, so every header a file names is read, under
 * any #if, and names made by macros (X-macro lists) are not seen; the
 * search above the file may find a header of the same name that the
 * compiler would not; the symbols of a header are those of its last analysis with
 * the lexer of the first file that included it.
 * Ownership: owns its cache; not the provider. Thread-safety: UI thread
 * only.
 */
#ifndef IDE_LANG_HEADERS_H
#define IDE_LANG_HEADERS_H

#include "ide/lang/IDEFileIndex.h"
#include "ide/lang/IDESpecLexer.h"
#include "ide/lang/IDESymbolTable.h"
#include "ui/UIStringList.h"

/* What the build of a file tells the language services (the IDE's builder): where its includes
 * are and the arguments its compiler gets, so the editor reads the file as the build does. */
class IDELanguageService;

class IDEBuildContext {
public:
    virtual ~IDEBuildContext();
    /* The directories where the includes of `file` are, appended to
     * `out`. */
    virtual void includeDirs(const char *file, UIStringList *out) = 0;
    /* The arguments the build gives the compiler of `file` (the step that compiles it, or the
     * program's step), the program first, appended to `out`; none when nothing builds it. */
    virtual void compileArguments(const char *file, UIStringList *out) = 0;
    /* The tool that step runs (an IDEToolInfo id: "sjasmplus", "z88dk"); "" when nothing
     * builds it. Default: "". */
    virtual void compileTool(const char *file, UIString *out);
    /* The platform the build of `file` is for (IDEToolchains' ids: "msx", "sms"); "" when
     * nothing builds it. Default: "". */
    virtual void compilePlatform(const char *file, UIString *out);
    /* The language id of the assembly of the CPU `file` is built for ("z80asm": its
     * platform's); "" when nothing builds it. Default: "". */
    virtual void assemblyLanguage(const char *file, UIString *out);
    /* The sources the build of `file` compiles with it (a project's, a loose file alone),
     * appended to `out`: where the definitions of what a header declares are. Default:
     * none. */
    virtual void sources(const char *file, UIStringList *out);
    /* The folder the build of `file` runs in (its project's), into `out`; "" when nothing
     * builds it. Default: "". */
    virtual void buildDir(const char *file, UIString *out);
    /* RIDE51's tools/, where the build's external commands (D-102) are looked for after the
     * project's own, into `out`; "" when none. Default: "". */
    virtual void commandTools(const char *file, UIString *out);
    /* Why the external commands of `file` must not run (D-114), or NULL when they may: those
     * of a trusted project's files. Default: NOT_TRUSTED. */
    virtual const char *commandsRefused(const char *file);
    /* The files the build writes before it compiles `file` (Z51's resources' module, D-143),
     * appended: each one's path to `paths`, its text to `texts`; the editor reads them there
     * as the build will, built or not. Default: none. */
    virtual void madeFiles(const char *file, UIStringList *paths, UIStringList *texts);

    static const char NOT_TRUSTED[];   /* "its commands run only in a trusted project" */
};

/* What reads a source's declarations, for a language whose sources IDEHeaders keeps besides C's
 * (an assembler's: sourceIndexes). */
class IDESourceReader {
public:
    virtual ~IDESourceReader() {}
    /* Its language's lexer: what it read is kept for that lexer. */
    virtual const IDESpecLexer &sourceLexer() const = 0;
    /* The declarations of `count` lines into `index`, what they include into `includes`. */
    virtual void readSource(const CoreStr *lines, int count, IDEFileIndex *index,
                            UIStringList *includes) const = 0;
};

class IDEHeaders {
public:
    IDEHeaders();
    ~IDEHeaders();

    void setProvider(IDEBuildContext *provider) { _provider = provider; }
    /* The provider's directories for `file` (none without one), appended to `out`: where
     * other languages look for what a file brings in (Z51's imports). */
    void includeDirs(const char *file, UIStringList *out) const
    {
        if (_provider != NULL) {
            _provider->includeDirs(file, out);
        }
    }
    /* The platform `file` is built for (IDEBuildContext::compilePlatform; "" without a
     * provider). */
    void compilePlatform(const char *file, UIString *out) const
    {
        out->set("");
        if (_provider != NULL) {
            _provider->compilePlatform(file, out);
        }
    }
    /* The language of `file`: by its name, the files of any assembler in its platform's
     * assembly (IDELanguages::forFile, IDEBuildContext::assemblyLanguage). */
    const IDELanguageService &languageOf(const char *file) const;
    /* The tool that compiles `file` (IDEBuildContext::compileTool; "" without a provider). */
    void compileTool(const char *file, UIString *out) const
    {
        out->set("");
        if (_provider != NULL) {
            _provider->compileTool(file, out);
        }
    }
    /* The folder the build of `file` runs in (IDEBuildContext::buildDir; "" without a
     * provider). */
    void buildDir(const char *file, UIString *out) const
    {
        out->set("");
        if (_provider != NULL) {
            _provider->buildDir(file, out);
        }
    }
    /* Where the build's commands are looked for (IDEBuildContext::commandTools; "" without a
     * provider). */
    void commandTools(const char *file, UIString *out) const
    {
        out->set("");
        if (_provider != NULL) {
            _provider->commandTools(file, out);
        }
    }
    /* Why the commands of `file` must not run (IDEBuildContext::commandsRefused;
     * IDEBuildContext::NOT_TRUSTED without a provider), or NULL. */
    const char *commandsRefused(const char *file) const
    {
        return _provider != NULL ? _provider->commandsRefused(file)
                                 : IDEBuildContext::NOT_TRUSTED;
    }
    /* The provider's files the build writes for `file` (none without one), appended. */
    void madeFiles(const char *file, UIStringList *paths, UIStringList *texts) const
    {
        if (_provider != NULL) {
            _provider->madeFiles(file, paths, texts);
        }
    }
    /* The provider's sources built with `file` (none without one), appended to `out`. */
    void sources(const char *file, UIStringList *out) const
    {
        if (_provider != NULL) {
            _provider->sources(file, out);
        }
    }
    /* The provider's compiler arguments for `file` (none without one), appended to `out`: what
     * a language analysed by its own compiler (Z51) is compiled with. */
    void compileArguments(const char *file, UIStringList *out) const
    {
        if (_provider != NULL) {
            _provider->compileArguments(file, out);
        }
    }

    /* Where the file `include` names ("<x.h>" or "\"x.h\"", as written) is, seen from `file`
     * with the provider's directories (as resolve does for collect); false: not found. */
    bool find(const char *file, const char *include, UIString *path) const
    {
        UIStringList dirs;
        includeDirs(file, &dirs);
        return resolve(file, include, dirs, path);
    }

    /* Adds to `out` the symbols of the files `includes` names ("<x.h>",
     * "\"x.h\"", as written) as seen from `file`, and of what they
     * include; and their indexes to `indexes` (const IDEFileIndex *). */
    void collect(const char *file, const UIStringList &includes, const IDESpecLexer &lexer,
                 IDESymbolTable *out, CoreArray *indexes);

    /* The definitions with a body (a function's, a type's) named `name` in the other sources
     * the build of `file` compiles (IDEBuildContext::sources) in `file`'s language, read and
     * kept as headers are, appended to `out` (IDESymbolRef): where Go to declaration finds a
     * function's body that `file` sees only declared in a header. */
    void definitions(const char *file, CoreStr name, const IDESpecLexer &lexer, CoreArray *out);

    /* The indexes (const IDEFileIndex *) of the sources the build of `file` compiles in its
     * language (`file`'s own only `withFile`), and of what they include, read and kept as
     * headers are, and of every other file read so far: what Go to symbol searches besides
     * the open documents. */
    void indexes(const char *file, const IDESpecLexer &lexer, bool withFile, CoreArray *out);
    /* The same for a language not read as C: the indexes of the sources the build of `file`
     * compiles in its language (`file`'s own only `withFile`) and of what they include (found
     * as find finds them, to MAX_DEPTH), read by `reader` and kept, each read again only when
     * it changed. */
    void sourceIndexes(const char *file, const IDESourceReader &reader, bool withFile,
                       CoreArray *out);
    /* A file's text split into lines (CoreStr into `data`; a "\r\n"'s '\r' left out). */
    static void splitLines(const char *data, size_t size, CoreArray *lines);
    /* The declarations without a body (prototypes) named `name` in the files read so far,
     * appended to `out` (IDESymbolRef): from a function's body to its prototype in a header
     * its file does not include. */
    void declarations(CoreStr name, CoreArray *out) const;

    /* Headers read and kept (tests). */
    int cached() const { return (int)_entries.count; }
    int reads() const { return _reads; }

private:
    struct Entry;

    IDEBuildContext    *_provider;
    CoreArray           _entries;   /* Entry*: read as C */
    CoreArray           _sources;   /* Entry*: read by an IDESourceReader (sourceIndexes) */
    int                 _reads;

    bool   resolve(const char *from, const char *include, const UIStringList &dirs,
                   UIString *path) const;
    Entry *entryFor(CoreArray *list, const char *path, const IDESpecLexer *lexer, char **data,
                    CoreArray *text);
    static void endText(char *data, CoreArray *text);
    Entry *load(const char *path, const IDESpecLexer &lexer);
    Entry *loadSource(const char *path, const IDESourceReader &reader);
    void   gatherSources(const char *from, const UIStringList &includes,
                         const IDESourceReader &reader, CoreArray *out, int depth);
    void   sourceEntries(const char *file, const IDESpecLexer &lexer, bool withFile,
                         CoreArray *out);
    void   gather(const char *from, const UIStringList &includes, const UIStringList &dirs,
                  const IDESpecLexer &lexer, UIStringList *seen, IDESymbolTable *out,
                  CoreArray *indexes, int depth);

    IDEHeaders(const IDEHeaders &);
    IDEHeaders &operator=(const IDEHeaders &);
};

#endif /* IDE_LANG_HEADERS_H */
