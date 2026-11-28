/*
 * ui/text/UITextSearch.cpp - Finding text in a buffer (see the header).
 */
#include "ui/text/UITextSearch.h"

#include <string.h>

UITextSearch::UITextSearch() : _re(NULL)
{
    memset(&_options, 0, sizeof _options);
    core_array_init(&_cols, sizeof(int));
}

UITextSearch::~UITextSearch()
{
    core_regex_destroy(_re);
    core_array_fini(&_cols);
}

/* Plain text as a regular expression: punctuation escaped. */
static void appendEscaped(CoreStrBuf *out, const char *text, size_t length)
{
    static const char SPECIAL[] = "\\.^$|()[]{}*+?";
    size_t i;
    for (i = 0; i < length; i++) {
        if (strchr(SPECIAL, text[i]) && text[i] != '\0') {
            core_strbuf_append_char(out, '\\');
        }
        core_strbuf_append_char(out, text[i]);
    }
}

bool UITextSearch::setPattern(const char *pattern, size_t length,
                              const UITextSearchOptions &options, CoreError *err)
{
    CoreStrBuf expr;

    core_regex_destroy(_re);
    _re = NULL;
    _options = options;
    if (length == 0) {
        return true;
    }
    core_strbuf_init(&expr);
    if (options.wholeWords) {
        core_strbuf_append_cstr(&expr, "\\b(?:");
    }
    if (options.regex) {
        core_strbuf_append(&expr, pattern, length);
    } else {
        appendEscaped(&expr, pattern, length);
    }
    if (options.wholeWords) {
        core_strbuf_append_cstr(&expr, ")\\b");
    }
    _re = core_regex_compile(expr.data, expr.len,
                             options.matchCase ? 0u : (unsigned)CORE_REGEX_IGNORE_CASE, err);
    core_strbuf_fini(&expr);
    return _re != NULL;
}

bool UITextSearch::firstIn(CoreStr line, int from, CoreRegexMatch *m)
{
    size_t at = (size_t)from;

    while (at <= line.len && core_regex_search(_re, line.ptr, line.len, at, m)) {
        if (m->end[0] > m->start[0]) {
            return true;
        }
        at = (size_t)m->start[0] + 1;   /* empty: look further */
        while (at < line.len && ((unsigned char)line.ptr[at] & 0xC0) == 0x80) {
            at++;
        }
    }
    return false;
}

int UITextSearch::matchesInLine(CoreStr line, CoreArray *out)
{
    CoreRegexMatch m;
    int            n = 0, at = 0;

    while (_re && firstIn(line, at, &m)) {
        int pair[2];
        pair[0] = (int)m.start[0];
        pair[1] = (int)m.end[0];
        core_array_append(out, &pair[0]);
        core_array_append(out, &pair[1]);
        at = pair[1];
        n++;
    }
    return n;
}

bool UITextSearch::findNext(const UITextBuffer &buffer, UITextPos from, bool wrap,
                            UITextSelection *match)
{
    CoreRegexMatch m;
    int            lines = buffer.lineCount(), i;

    if (!_re) {
        return false;
    }
    /* From the cursor to the end, then (wrapping) the lines before it and
     * the cursor's own line from its start. */
    for (i = 0; i <= lines; i++) {
        int line = (from.line + i) % lines;
        int start = i == 0 ? from.column : 0;
        if (i > 0 && line == 0 && !wrap) {
            return false;
        }
        if (firstIn(buffer.line(line), start, &m)) {
            match->anchor = uiTextPos(line, (int)m.start[0]);
            match->cursor = uiTextPos(line, (int)m.end[0]);
            return true;
        }
    }
    return false;
}

bool UITextSearch::findPrevious(const UITextBuffer &buffer, UITextPos before, bool wrap,
                                UITextSelection *match)
{
    int lines = buffer.lineCount(), i;

    if (!_re) {
        return false;
    }
    for (i = 0; i <= lines; i++) {
        int     line = ((before.line - i) % lines + lines) % lines;
        int     limit = i == 0 ? before.column : 0x7FFFFFFF, k, best = -1;
        int     n;
        if (i > 0 && line == lines - 1 && !wrap) {
            return false;
        }
        core_array_clear(&_cols);
        n = matchesInLine(buffer.line(line), &_cols);
        for (k = 0; k < n; k++) {
            if (*CORE_ARRAY_AT(&_cols, int, (size_t)(2 * k + 1)) <= limit) {
                best = k;
            }
        }
        if (best >= 0) {
            match->anchor = uiTextPos(line, *CORE_ARRAY_AT(&_cols, int, (size_t)(2 * best)));
            match->cursor = uiTextPos(line, *CORE_ARRAY_AT(&_cols, int, (size_t)(2 * best + 1)));
            return true;
        }
    }
    return false;
}

int UITextSearch::count(const UITextBuffer &buffer, const UITextPos *at, int *index)
{
    int total = 0, line, k;

    if (index) {
        *index = 0;
    }
    for (line = 0; _re && line < buffer.lineCount(); line++) {
        int n;
        core_array_clear(&_cols);
        n = matchesInLine(buffer.line(line), &_cols);
        for (k = 0; at && index && line == at->line && k < n; k++) {
            if (*CORE_ARRAY_AT(&_cols, int, (size_t)(2 * k)) == at->column) {
                *index = total + k + 1;
            }
        }
        total += n;
    }
    return total;
}

void UITextSearch::replacement(CoreStr line, int start, int end, const char *with,
                               size_t withLength, CoreStrBuf *out)
{
    CoreRegexMatch m;
    size_t         i;

    if (!_options.regex || !_re || !core_regex_search(_re, line.ptr, line.len, (size_t)start,
                                                      &m) || m.start[0] != start ||
        m.end[0] != end) {
        core_strbuf_append(out, with, withLength);
        return;
    }
    for (i = 0; i < withLength; i++) {
        char next = i + 1 < withLength ? with[i + 1] : '\0';
        if (with[i] == '$' && next >= '0' && next <= '9') {
            int g = next - '0';
            if (m.start[g] >= 0) {
                core_strbuf_append(out, line.ptr + m.start[g], (size_t)(m.end[g] - m.start[g]));
            }
            i++;
        } else if (with[i] == '$' && next == '$') {
            core_strbuf_append_char(out, '$');
            i++;
        } else {
            core_strbuf_append_char(out, with[i]);
        }
    }
}
