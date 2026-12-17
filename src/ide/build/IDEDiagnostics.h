/*
 * ide/build/IDEDiagnostics.h - What tools say about the code (05 §5): the
 * Diagnostic stream from a tool's output to the problems and the editor,
 * and the parser that reads it, as each tool's format says.
 *
 * A format (IDEDiagnosticFormat: a tool's, from its file of the catalog,
 * D-097) is a list of line rules: a regular expression (core/regex) and
 * which of its groups hold the file, line, column, severity word, code and
 * message. A rule either makes a diagnostic of each line it matches or only
 * marks the line's severity (the summary a tool prints, "Error: Linker
 * returned a bad status"), or only gives the place of the diagnostics
 * before it that have none (WLA-DX's "  at main.asm:12" after its
 * errors). The first rule that matches decides. A
 * diagnostic of severity "note" belongs to the diagnostic before it (GCC
 * and Open Watcom explain an error with notes on the lines after it); one
 * of severity "info" is information of its own (VS Code's third severity).
 * Severity words are read without case ("Error", "warning", "fatal error").
 *
 * File names are taken relative to the directory the tool ran in, and
 * stored absolute and normalized. A diagnostic said again, the same in
 * every part (SjASMPlus repeats some in each pass), is the one there is.
 *
 * Limits: one line per rule (a message of several lines is its first, its
 * notes, or its place after it; any other needs a code adapter, none so
 * far).
 * Ownership: the parser owns its diagnostics and compiled rules; formats
 * are the catalog's. Thread-safety: one thread at a time per parser.
 */
#ifndef IDE_BUILD_DIAGNOSTICS_H
#define IDE_BUILD_DIAGNOSTICS_H

#include "core/array.h"
#include "core/regex.h"
#include "ui/UIString.h"
#include "ui/UIStringList.h"

enum IDESeverity {
    IDE_SEVERITY_NONE,      /* plain output */
    IDE_SEVERITY_NOTE,      /* part of the diagnostic before it */
    IDE_SEVERITY_INFO,      /* information of its own (z51's: what an imm parameter costs) */
    IDE_SEVERITY_WARNING,
    IDE_SEVERITY_ERROR,
    IDE_SEVERITY_COUNT
};

struct IDEDiagnostic {
    UIString     file;         /* absolute; empty when the tool names none (a linker) */
    int          line;         /* from 1; 0: none */
    int          column;       /* from 1; 0: none */
    IDESeverity  severity;
    UIString     code;         /* "E1011"; may be empty */
    UIString     message;
    UIStringList notes;        /* the notes that explain it */
    int          outputLine;   /* the line of the output it came from */
};

/* What a rule does with the lines it matches. */
enum IDERuleKind {
    IDE_RULE_DIAGNOSTIC,   /* a diagnostic (or a note of the one before) */
    IDE_RULE_MARK,         /* only the line's severity */
    IDE_RULE_PLACE         /* the file and line of the diagnostics before it that name none,
                              since its tool started (WLA-DX says where after what) */
};

/* One rule. Groups are numbers of the expression's groups; 0: none. */
struct IDEDiagnosticRule {
    const char *pattern;
    IDERuleKind kind;
    IDESeverity severity;   /* used when there is no severity word */
    int file, line, column, word, code, message;
};

struct IDEDiagnosticFormat {
    const char              *id;      /* the tool's: "openwatcom" */
    const IDEDiagnosticRule *rules;
    int                      ruleCount;
};

class IDEDiagnosticParser {
public:
    IDEDiagnosticParser();
    ~IDEDiagnosticParser();

    /* The format of tool `id` (IDETools), or NULL. */
    static const IDEDiagnosticFormat *findFormat(const char *id);
    /* The severity a word names ("Error", "warning"), NONE if none. */
    static IDESeverity                severityOf(CoreStr word);

    /* Reads lines of tool `id`'s format from a tool run in `workingDir` from
     * now on (a build runs several tools); the diagnostics read before stay,
     * but a note no longer joins them. False if there is no such tool. */
    bool setFormat(const char *id, const char *workingDir, CoreError *err);
    void clear();

    /* Reads output line number `outputLine`. Returns its severity (NONE
     * for plain text); `*diagnostic` (if not NULL) gets the index of the
     * diagnostic the line made or explains, or -1. */
    IDESeverity parseLine(CoreStr line, int outputLine, int *diagnostic);

    int                  count() const { return (int)_diagnostics.count; }
    const IDEDiagnostic &at(int index) const;
    int                  errorCount() const { return _counts[IDE_SEVERITY_ERROR]; }
    int                  warningCount() const { return _counts[IDE_SEVERITY_WARNING]; }

private:
    const IDEDiagnosticFormat *_format;
    CoreArray                  _rules;         /* CoreRegex*: one per rule of the format */
    CoreArray                  _diagnostics;   /* IDEDiagnostic* */
    UIString                   _workingDir;
    int                        _counts[IDE_SEVERITY_COUNT];
    int                        _noteTarget;    /* the diagnostic a note joins, or -1 */
    int                        _firstOfTool;   /* the first diagnostic of the tool running */

    void        dropRules();
    int         add(const IDEDiagnosticRule &rule, CoreStr line, const CoreRegexMatch &m,
                    IDESeverity severity, int outputLine);
    int         place(const IDEDiagnosticRule &rule, CoreStr line, const CoreRegexMatch &m);
    void        setFile(IDEDiagnostic *d, CoreStr file) const;
    static CoreStr group(CoreStr line, const CoreRegexMatch &m, int index);
    static int     number(CoreStr text);

    IDEDiagnosticParser(const IDEDiagnosticParser &);
    IDEDiagnosticParser &operator=(const IDEDiagnosticParser &);
};

#endif /* IDE_BUILD_DIAGNOSTICS_H */
