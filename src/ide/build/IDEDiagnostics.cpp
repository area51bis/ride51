#include "ide/build/IDEDiagnostics.h"

#include "core/path.h"

#include <string.h>

/* ---- Formats ------------------------------------------------------------- */

/* Open Watcom (wcl, wcc, wpp, wlink):
 *   hello.c(13): Error! E1011: Symbol 'x' has not been declared
 *   hello.c(11): Note! N2003: source conversion type is 'int'
 *   Error! E2028: foo_ is an undefined reference              (wlink)
 *   Error: Compiler returned a bad status compiling 'hello.c' (wcl) */
static const IDEDiagnosticRule WATCOM_RULES[] = {
    { "^(.+)\\((\\d+)\\): (\\w+)! ([A-Z]\\d+): (.*)$", IDE_RULE_DIAGNOSTIC, IDE_SEVERITY_NONE,
      1, 2, 0, 3, 4, 5 },
    { "^(\\w+)! ([A-Z]\\d+): (.*)$", IDE_RULE_DIAGNOSTIC, IDE_SEVERITY_NONE, 0, 0, 0, 1, 2, 3 },
    { "^Error: ", IDE_RULE_MARK, IDE_SEVERITY_ERROR, 0, 0, 0, 0, 0, 0 },
};

/* NASM:
 *   main.asm:12: error: invalid combination of opcode and operands
 *   main.asm:3: warning: label alone on a line without a colon [-w+label-orphan]
 *   nasm: fatal: unable to open input file `bad.asm'                (no file) */
static const IDEDiagnosticRule NASM_RULES[] = {
    { "^(.+):(\\d+): (\\w+): (.*)$", IDE_RULE_DIAGNOSTIC, IDE_SEVERITY_NONE, 1, 2, 0, 3, 0, 4 },
    { "^nasm: (\\w+): (.*)$", IDE_RULE_DIAGNOSTIC, IDE_SEVERITY_NONE, 0, 0, 0, 1, 0, 2 },
};

/* GCC and Clang (DJGPP, later), and make's failure:
 *   src/main.c:12:5: error: 'x' undeclared (first use in this function)
 *   src/main.c:3: warning: no newline at end of file
 *   C:\src\main.c:12:5: fatal error: stdio.h: No such file or directory
 *   make: *** [Makefile:4: game.exe] Error 1                     (a mark) */
static const IDEDiagnosticRule GCC_RULES[] = {
    { "^(.+?):(\\d+):(\\d+): (\\w+(?: error)?): (.*)$", IDE_RULE_DIAGNOSTIC,
      IDE_SEVERITY_NONE, 1, 2, 3, 4, 0, 5 },
    { "^(.+?):(\\d+): (\\w+(?: error)?): (.*)$", IDE_RULE_DIAGNOSTIC, IDE_SEVERITY_NONE,
      1, 2, 0, 3, 0, 4 },
    { "^g?make(?:\\[\\d+\\])?: \\*\\*\\* ", IDE_RULE_MARK, IDE_SEVERITY_ERROR,
      0, 0, 0, 0, 0, 0 },
};

/* SjASMPlus (--fullpath=on --msg=war; some errors are said again in each
 * pass: one diagnostic):
 *   /p/src/main.asm(12): error: Label not found: nowhere
 *   /p/src/main.asm(4): warning: value 0x12C is truncated to 8bit value: 0x2C
 *   /p/src/main.asm(9): warning[out0]: 'out (c),0' is unstable on CMOS based chips
 *   error: opening file: missing.asm                               (no file) */
static const IDEDiagnosticRule SJASMPLUS_RULES[] = {
    { "^(.+)\\((\\d+)\\): (\\w+)(?:\\[(\\w+)\\])?: (.*)$", IDE_RULE_DIAGNOSTIC,
      IDE_SEVERITY_NONE, 1, 2, 0, 3, 4, 5 },
    { "^(error|warning): (.*)$", IDE_RULE_DIAGNOSTIC, IDE_SEVERITY_NONE, 0, 0, 0, 1, 0, 2 },
};

/* z88dk's tools: sccz80 as GCC ("f.c:3:14: fatal error: ..."), zsdcc with a number
 * ("f.c:3: error 20: ...", the number the code), z80asm without a column; the linker names a
 * C line as -debug wrote it ("f.c::main::1::3:18: error: undefined symbol: _x"). */
static const IDEDiagnosticRule Z88DK_RULES[] = {
    { "^(.+?)::[^:]*::\\d+::\\d+:(\\d+): (\\w+(?: error)?): (.*)$", IDE_RULE_DIAGNOSTIC,
      IDE_SEVERITY_NONE, 1, 2, 0, 3, 0, 4 },
    { "^(.+?):(\\d+):(\\d+): (\\w+(?: error)?): (.*)$", IDE_RULE_DIAGNOSTIC, IDE_SEVERITY_NONE,
      1, 2, 3, 4, 0, 5 },
    { "^(.+?):(\\d+): (\\w+) (\\d+): (.*)$", IDE_RULE_DIAGNOSTIC, IDE_SEVERITY_NONE, 1, 2, 0, 3,
      4, 5 },
    { "^(.+?):(\\d+): (\\w+(?: error)?): (.*)$", IDE_RULE_DIAGNOSTIC, IDE_SEVERITY_NONE, 1, 2, 0,
      3, 0, 4 },
};

static const IDEDiagnosticFormat FORMATS[] = {
    { "watcom", WATCOM_RULES, (int)CORE_ARRAY_COUNT(WATCOM_RULES) },
    { "nasm", NASM_RULES, (int)CORE_ARRAY_COUNT(NASM_RULES) },
    { "gcc", GCC_RULES, (int)CORE_ARRAY_COUNT(GCC_RULES) },
    { "sjasmplus", SJASMPLUS_RULES, (int)CORE_ARRAY_COUNT(SJASMPLUS_RULES) },
    { "z88dk", Z88DK_RULES, (int)CORE_ARRAY_COUNT(Z88DK_RULES) },
};

/* Severity words, compared without case. */
static const struct {
    const char *word;
    IDESeverity severity;
} SEVERITY_WORDS[] = {
    { "error", IDE_SEVERITY_ERROR },     { "fatal", IDE_SEVERITY_ERROR },
    { "fatal error", IDE_SEVERITY_ERROR }, { "warning", IDE_SEVERITY_WARNING },
    { "note", IDE_SEVERITY_NOTE },       { "info", IDE_SEVERITY_INFO },
};

const IDEDiagnosticFormat *IDEDiagnosticParser::findFormat(const char *id)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(FORMATS); i++) {
        if (strcmp(FORMATS[i].id, id) == 0) {
            return &FORMATS[i];
        }
    }
    return NULL;
}

static bool equalsFolded(CoreStr a, const char *b)
{
    size_t i;
    for (i = 0; i < a.len && b[i]; i++) {
        char c = a.ptr[i];
        if ((c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c) != b[i]) {
            return false;
        }
    }
    return i == a.len && !b[i];
}

IDESeverity IDEDiagnosticParser::severityOf(CoreStr word)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(SEVERITY_WORDS); i++) {
        if (equalsFolded(word, SEVERITY_WORDS[i].word)) {
            return SEVERITY_WORDS[i].severity;
        }
    }
    return IDE_SEVERITY_NONE;
}

/* ---- Parser -------------------------------------------------------------- */

IDEDiagnosticParser::IDEDiagnosticParser() : _format(NULL), _noteTarget(-1)
{
    core_array_init(&_rules, sizeof(CoreRegex *));
    core_array_init(&_diagnostics, sizeof(IDEDiagnostic *));
    memset(_counts, 0, sizeof _counts);
}

IDEDiagnosticParser::~IDEDiagnosticParser()
{
    clear();
    dropRules();
    core_array_fini(&_rules);
    core_array_fini(&_diagnostics);
}

void IDEDiagnosticParser::dropRules()
{
    size_t i;
    for (i = 0; i < _rules.count; i++) {
        core_regex_destroy(*CORE_ARRAY_AT(&_rules, CoreRegex *, i));
    }
    core_array_clear(&_rules);
    _format = NULL;
}

void IDEDiagnosticParser::clear()
{
    size_t i;
    for (i = 0; i < _diagnostics.count; i++) {
        delete *CORE_ARRAY_AT(&_diagnostics, IDEDiagnostic *, i);
    }
    core_array_clear(&_diagnostics);
    memset(_counts, 0, sizeof _counts);
    _noteTarget = -1;
}

bool IDEDiagnosticParser::setFormat(const char *id, const char *workingDir, CoreError *err)
{
    const IDEDiagnosticFormat *format = findFormat(id);
    int                        i;

    _noteTarget = -1;
    _workingDir.set(workingDir);
    if (format == _format && format) {
        return true;
    }
    dropRules();
    if (!format) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "no diagnostic format \"%s\"", id);
        return false;
    }
    for (i = 0; i < format->ruleCount; i++) {
        const char *p = format->rules[i].pattern;
        CoreRegex  *re = core_regex_compile(p, strlen(p), 0, err);
        CORE_VERIFY(re != NULL);   /* built-in rules always compile (tested) */
        core_array_append(&_rules, &re);
    }
    _format = format;
    return true;
}

const IDEDiagnostic &IDEDiagnosticParser::at(int index) const
{
    CORE_ASSERT(index >= 0 && index < count());
    return **CORE_ARRAY_AT(&_diagnostics, IDEDiagnostic *, (size_t)index);
}

CoreStr IDEDiagnosticParser::group(CoreStr line, const CoreRegexMatch &m, int index)
{
    if (index <= 0 || m.start[index] < 0) {
        return core_str_make(line.ptr, 0);
    }
    return core_str_make(line.ptr + m.start[index], (size_t)(m.end[index] - m.start[index]));
}

/* A decimal number (digits only, as the rules capture them); 0 if none. */
int IDEDiagnosticParser::number(CoreStr text)
{
    size_t i;
    long   n = 0;
    for (i = 0; i < text.len && n < 100000000L; i++) {
        n = n * 10 + (text.ptr[i] - '0');
    }
    return (int)n;
}

/* Makes a diagnostic of `line`, or a note of the previous one; returns
 * the index of the one it went to. */
int IDEDiagnosticParser::add(const IDEDiagnosticRule &rule, CoreStr line,
                             const CoreRegexMatch &m, IDESeverity severity, int outputLine)
{
    CoreStr        file = group(line, m, rule.file);
    CoreStr        message = group(line, m, rule.message);
    IDEDiagnostic *d;

    if (severity == IDE_SEVERITY_NOTE && _noteTarget >= 0) {
        d = *CORE_ARRAY_AT(&_diagnostics, IDEDiagnostic *, (size_t)_noteTarget);
        d->notes.add(UIString(message.ptr, message.len).cStr());
        return _noteTarget;
    }
    d = new IDEDiagnostic();
    if (file.len > 0) {
        CoreStrBuf path;
        core_strbuf_init(&path);
        core_strbuf_append_cstr(&path, _workingDir.cStr());
        core_path_append(&path, file);   /* an absolute name replaces the directory */
        core_path_normalize(&path);
        d->file.set(core_strbuf_cstr(&path));
        core_strbuf_fini(&path);
    }
    d->line = number(group(line, m, rule.line));
    d->column = number(group(line, m, rule.column));
    d->severity = severity;
    d->code.set(group(line, m, rule.code).ptr, group(line, m, rule.code).len);
    d->message.set(message.ptr, message.len);
    d->outputLine = outputLine;
    for (int i = 0; i < count(); i++) {          /* said again: the one there is */
        const IDEDiagnostic *o = *CORE_ARRAY_AT(&_diagnostics, IDEDiagnostic *, (size_t)i);
        if (o->line == d->line && o->column == d->column && o->severity == d->severity &&
            o->file.equals(d->file.cStr()) && o->code.equals(d->code.cStr()) &&
            o->message.equals(d->message.cStr())) {
            delete d;
            _noteTarget = i;
            return i;
        }
    }
    core_array_append(&_diagnostics, &d);
    _counts[severity]++;
    _noteTarget = count() - 1;
    return _noteTarget;
}

IDESeverity IDEDiagnosticParser::parseLine(CoreStr line, int outputLine, int *diagnostic)
{
    CoreRegexMatch m;
    int            i;

    if (diagnostic) {
        *diagnostic = -1;
    }
    for (i = 0; _format && i < _format->ruleCount; i++) {
        const IDEDiagnosticRule &rule = _format->rules[i];
        CoreRegex  *re = *CORE_ARRAY_AT(&_rules, CoreRegex *, (size_t)i);
        IDESeverity severity;
        int         index;

        if (!core_regex_search(re, line.ptr, line.len, 0, &m)) {
            continue;
        }
        severity = rule.word ? severityOf(group(line, m, rule.word)) : rule.severity;
        if (severity == IDE_SEVERITY_NONE) {
            continue;   /* "Foo! X1: ..." with an unknown word: not ours */
        }
        if (rule.kind == IDE_RULE_DIAGNOSTIC) {
            index = add(rule, line, m, severity, outputLine);
            if (diagnostic) {
                *diagnostic = index;
            }
        }
        return severity;
    }
    return IDE_SEVERITY_NONE;
}
