#include "ide/build/IDEDiagnostics.h"

#include "core/path.h"
#include "ide/tools/IDETools.h"

#include <string.h>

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
    const IDEToolInfo *tool = IDETools::find(id);
    return tool ? tool->diagnostics : NULL;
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

IDEDiagnosticParser::IDEDiagnosticParser() : _format(NULL), _noteTarget(-1), _firstOfTool(0)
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
    _firstOfTool = 0;
}

bool IDEDiagnosticParser::setFormat(const char *id, const char *workingDir, CoreError *err)
{
    const IDEDiagnosticFormat *format = findFormat(id);
    int                        i;

    _noteTarget = -1;
    _firstOfTool = count();
    _workingDir.set(workingDir);
    if (format == _format && format) {
        return true;
    }
    dropRules();
    if (!format) {
        core_error_set(err, CORE_STATUS_NOT_FOUND, "no tool \"%s\" to read the output of", id);
        return false;
    }
    for (i = 0; i < format->ruleCount; i++) {
        const char *p = format->rules[i].pattern;
        CoreRegex  *re = core_regex_compile(p, strlen(p), 0, err);
        CORE_VERIFY(re != NULL);   /* the catalog's rules compile (checked when read) */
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
    setFile(d, file);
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

/* `file` (as the tool named it) as `d`'s file; nothing if empty. */
void IDEDiagnosticParser::setFile(IDEDiagnostic *d, CoreStr file) const
{
    CoreStrBuf path;
    if (file.len == 0) {
        return;
    }
    core_strbuf_init(&path);
    core_strbuf_append_cstr(&path, _workingDir.cStr());
    core_path_append(&path, file);   /* an absolute name replaces the directory */
    core_path_normalize(&path);
    d->file.set(core_strbuf_cstr(&path));
    core_strbuf_fini(&path);
}

/* Gives the place `line` names to the diagnostics of the tool before it that have none;
 * returns the last of them, or -1 if none. */
int IDEDiagnosticParser::place(const IDEDiagnosticRule &rule, CoreStr line,
                               const CoreRegexMatch &m)
{
    int last = -1;
    for (int i = count() - 1; i >= _firstOfTool; i--) {
        IDEDiagnostic *d = *CORE_ARRAY_AT(&_diagnostics, IDEDiagnostic *, (size_t)i);
        if (!d->file.empty()) {
            break;
        }
        setFile(d, group(line, m, rule.file));
        d->line = number(group(line, m, rule.line));
        d->column = number(group(line, m, rule.column));
        last = last < 0 ? i : last;
    }
    return last;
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
        if (rule.kind == IDE_RULE_PLACE) {
            index = place(rule, line, m);
            if (index < 0) {
                continue;
            }
            if (diagnostic) {
                *diagnostic = index;
            }
            return at(index).severity;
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
