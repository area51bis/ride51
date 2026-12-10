#include "ui/text/UICodeScan.h"

#include "ui/text/UINameMatch.h"
#include "ui/text/UITextLexer.h"

#include <string.h>

/* The brackets in pairs: an opener at an even index, its closer after it. */
static const char BRACKETS[] = "()[]{}";

/* The directives of a conditional ("#if" ... "#endif"; C's and Z51's) */
enum Directive { DIRECTIVE_NONE, DIRECTIVE_OPEN, DIRECTIVE_BRANCH, DIRECTIVE_CLOSE };
static const struct {
    const char *name;
    Directive   kind;
} DIRECTIVES[] = {
    { "if", DIRECTIVE_OPEN },       { "ifdef", DIRECTIVE_OPEN },   { "ifndef", DIRECTIVE_OPEN },
    { "elif", DIRECTIVE_BRANCH },   { "elifdef", DIRECTIVE_BRANCH },
    { "elifndef", DIRECTIVE_BRANCH }, { "else", DIRECTIVE_BRANCH }, { "endif", DIRECTIVE_CLOSE },
};

UICodeKinds::~UICodeKinds() {}

UICodeScan::UICodeScan(UICodeKinds &code)
    : _code(code), _text(code.codeText()), _line(-1), _found(false)
{
    core_array_init(&_kinds, sizeof(uint8_t));
    _best.from = _best.to = uiTextPos(0, 0);
}

UICodeScan::~UICodeScan()
{
    core_array_fini(&_kinds);
}

/* ---- Bytes --------------------------------------------------------------------- */

/* A position is the byte at it; a line's length is its line break (or the text's end). */
char UICodeScan::byteAt(UITextPos at) const
{
    CoreStr line = _text.line(at.line);
    return at.column < (int)line.len ? line.ptr[at.column] : '\n';
}

uint8_t UICodeScan::kindAt(UITextPos at)
{
    if (at.line != _line) {
        _code.codeKinds(at.line, &_kinds);
        _line = at.line;
    }
    return at.column < (int)_kinds.count ? *CORE_ARRAY_AT(&_kinds, uint8_t, (size_t)at.column)
                                         : (uint8_t)UI_TOKEN_TEXT;
}

bool UICodeScan::isCode(UITextPos at)
{
    uint8_t kind = kindAt(at);
    return kind != UI_TOKEN_COMMENT && kind != UI_TOKEN_STRING && kind != UI_TOKEN_ESCAPE;
}

bool UICodeScan::isBlank(UITextPos at)
{
    char c = byteAt(at);
    return c == ' ' || c == '\t' || c == '\n';
}

bool UICodeScan::back(UITextPos *at, int origin) const
{
    if (at->column > 0) {
        at->column--;
    } else if (at->line > 0 && origin - (at->line - 1) <= MAX_LINES) {
        at->line--;
        at->column = _text.lineLength(at->line);   /* its line break */
    } else {
        return false;
    }
    return true;
}

bool UICodeScan::forward(UITextPos *at, int origin) const
{
    if (at->column < _text.lineLength(at->line)) {
        at->column++;
    } else if (at->line + 1 < _text.lineCount() && at->line + 1 - origin <= MAX_LINES) {
        at->line++;
        at->column = 0;
    } else {
        return false;
    }
    return true;
}

/* The position after the byte at `at`. */
static UITextPos after(UITextPos at)
{
    return uiTextPos(at.line, at.column + 1);
}

/* ---- Brackets ------------------------------------------------------------------ */

bool UICodeScan::findMatch(UITextPos from, const char *pair, int step, UITextPos *out)
{
    char      mine = pair[step > 0 ? 0 : 1], other = pair[step > 0 ? 1 : 0];
    int       depth = 1;
    UITextPos p = from;
    while (step > 0 ? forward(&p, from.line) : back(&p, from.line)) {
        char c = byteAt(p);
        if ((c != mine && c != other) || !isCode(p)) {
            continue;
        }
        depth += c == mine ? 1 : -1;
        if (depth == 0) {
            *out = p;
            return true;
        }
    }
    return false;
}

/* Back from `from`: a closer is skipped with its opener; the first opener left whose match
 * reaches `to` holds the range. */
bool UICodeScan::enclosing(UITextPos from, UITextPos to, UITextPos *open, UITextPos *close)
{
    int       depth[3] = { 0, 0, 0 };
    UITextPos p = from;
    while (back(&p, from.line)) {
        char        c = byteAt(p);
        const char *hit = c != '\0' ? strchr(BRACKETS, c) : NULL;
        int         k, closer;
        if (hit == NULL || !isCode(p)) {
            continue;
        }
        k = (int)(hit - BRACKETS) / 2;
        closer = (int)(hit - BRACKETS) % 2;
        if (closer) {
            depth[k]++;
        } else if (depth[k] > 0) {
            depth[k]--;
        } else if (findMatch(p, BRACKETS + 2 * k, 1, close) && to <= after(*close)) {
            *open = p;
            return true;
        }
    }
    return false;
}

/* ---- Ranges -------------------------------------------------------------------- */

void UICodeScan::consider(UITextPos from, UITextPos to, const Range &r)
{
    bool holds = r.from <= from && to <= r.to && r.from <= r.to;
    if (!holds || (r.from == from && r.to == to)) {
        return;
    }
    if (_found) {
        bool inBest = _best.from <= r.from && r.to <= _best.to;
        bool holdsBest = r.from <= _best.from && _best.to <= r.to;
        if (holdsBest || (!inBest && _text.distance(r.from, r.to) >=
                                         _text.distance(_best.from, _best.to))) {
            return;
        }
    }
    _best = r;
    _found = true;
}

UICodeScan::Range UICodeScan::trimmed(Range r, bool comments)
{
    while (r.from < r.to &&
           (isBlank(r.from) || (comments && kindAt(r.from) == UI_TOKEN_COMMENT)) &&
           forward(&r.from, r.from.line)) {
    }
    while (r.from < r.to) {
        UITextPos p = r.to;
        if (!back(&p, p.line) || !(isBlank(p) || (comments && kindAt(p) == UI_TOKEN_COMMENT))) {
            break;
        }
        r.to = p;
    }
    return r;
}

/* The name the range is in (or ends just after), then with the brackets after it. */
void UICodeScan::word(UITextPos from, UITextPos to)
{
    CoreStr line = _text.line(from.line);
    int     a = from.column, b = from.column;
    Range   r;
    if (from.line != to.line) {
        return;
    }
    while (a > 0 && UINameMatch::isNameByte(line.ptr[a - 1])) {
        a--;
    }
    while (b < (int)line.len && UINameMatch::isNameByte(line.ptr[b])) {
        b++;
    }
    r.from = uiTextPos(from.line, a);
    r.to = uiTextPos(from.line, b);
    if (b > a) {
        consider(from, to, r);
    }
    while (b < (int)line.len && (line.ptr[b] == ' ' || line.ptr[b] == '\t')) {
        b++;
    }
    if (b > a && b < (int)line.len && (line.ptr[b] == '(' || line.ptr[b] == '[') &&
        isCode(uiTextPos(from.line, b)) &&
        findMatch(uiTextPos(from.line, b), line.ptr[b] == '(' ? "()" : "[]", 1, &r.to)) {
        r.to = after(r.to);   /* a call or an element: the name with its brackets */
        consider(from, to, r);
    }
}

/* The string (its text, then with its quotes) or the comment the range starts in. */
void UICodeScan::token(UITextPos from, UITextPos to)
{
    CoreStr line = _text.line(from.line);
    uint8_t kind = kindAt(from);
    bool    string = kind == UI_TOKEN_STRING || kind == UI_TOKEN_ESCAPE;
    int     a = from.column, b = from.column;
    Range   r;
    if (from.line != to.line || from.column >= (int)line.len ||
        !(string || kind == UI_TOKEN_COMMENT)) {
        return;
    }
    for (;;) {   /* the bytes of its kind (a string's escapes are its own) */
        uint8_t k = a > 0 ? kindAt(uiTextPos(from.line, a - 1)) : (uint8_t)UI_TOKEN_KIND_COUNT;
        if (!(string ? k == UI_TOKEN_STRING || k == UI_TOKEN_ESCAPE : k == kind)) {
            break;
        }
        a--;
    }
    for (;;) {
        uint8_t k = b < (int)line.len ? kindAt(uiTextPos(from.line, b))
                                      : (uint8_t)UI_TOKEN_KIND_COUNT;
        if (!(string ? k == UI_TOKEN_STRING || k == UI_TOKEN_ESCAPE : k == kind)) {
            break;
        }
        b++;
    }
    r.from = uiTextPos(from.line, a);
    r.to = uiTextPos(from.line, b);
    if (string && b - a >= 2 && strchr("\"'`", line.ptr[a]) != NULL &&
        line.ptr[b - 1] == line.ptr[a]) {
        Range text = { uiTextPos(from.line, a + 1), uiTextPos(from.line, b - 1) };
        consider(from, to, text);
    }
    consider(from, to, r);
}

/* The lines of the range without the blanks around them. */
void UICodeScan::lines(UITextPos from, UITextPos to)
{
    int   first = from.line, last = to.line;
    Range r;
    if (last > first && to.column == 0) {
        last--;   /* it ends at a line's start: that line is not in it */
    }
    r.from = uiTextPos(first, 0);
    r.to = uiTextPos(last, _text.lineLength(last));
    consider(from, to, trimmed(r, false));
}

/* The first code byte from `at` on (blanks and comments skipped), within `end`. */
UITextPos UICodeScan::nextCode(UITextPos at, UITextPos end)
{
    while (at < end && (isBlank(at) || kindAt(at) == UI_TOKEN_COMMENT) && forward(&at, at.line)) {
    }
    return at;
}

/* In `within`: from the start of the line the range starts on, or after the ';', '{' or '}'
 * before it on that line, to the line's end, a ';', or past the block it opens (on its line or
 * the next: "if (x) {", "int main()\n{"); brackets left open go on to the lines they close. */
void UICodeScan::statement(UITextPos from, UITextPos to, const Range &within)
{
    Range     r = within;
    UITextPos p = from;
    int       depth = 0;
    while (within.from < p && back(&p, from.line)) {
        char        c = byteAt(p);
        const char *hit = c != '\0' ? strchr(BRACKETS, c) : NULL;
        if (c == '\n' && depth == 0) {
            r.from = uiTextPos(p.line + 1, 0);
            break;
        }
        if ((hit == NULL && c != ';') || !isCode(p)) {
            continue;
        }
        if (hit != NULL && (hit - BRACKETS) % 2 == 1 && !(c == '}' && depth == 0)) {
            depth++;
        } else if (hit != NULL && depth > 0) {
            depth--;
        } else if (depth == 0) {
            r.from = after(p);   /* ';', '}', or an opener left open */
            break;
        }
    }
    p = from;
    depth = 0;
    while (p < within.to) {
        char        c = byteAt(p);
        const char *hit = c != '\0' ? strchr(BRACKETS, c) : NULL;
        UITextPos   close;
        if (c == '\n' && depth == 0 && to <= p) {   /* its line ends, but a block opens */
            UITextPos next = nextCode(p, within.to);
            if (!(next < within.to && byteAt(next) == '{' && isCode(next))) {
                r.to = p;
                break;
            }
        } else if ((hit != NULL || c == ';') && isCode(p)) {
            if (c == '{' && depth == 0 && findMatch(p, "{}", 1, &close) && close < within.to) {
                if (to <= after(close)) {   /* the block it opens is part of it */
                    r.to = after(close);
                    break;
                }
                p = close;   /* a block inside the range: on after it */
            } else if (hit != NULL && (hit - BRACKETS) % 2 == 0) {
                depth++;
            } else if (hit != NULL && depth > 0) {
                depth--;
            } else if (to <= after(p) && (c == ';' || depth == 0)) {
                r.to = c == ';' ? after(p) : p;   /* its ';', or the closer of `within` */
                break;
            }
        }
        if (!forward(&p, from.line)) {
            break;
        }
    }
    consider(from, to, trimmed(r, true));
}

/* "#", blanks, a name of DIRECTIVES, as the line's first code */
int UICodeScan::directive(int line)
{
    CoreStr text = _text.line(line);
    size_t  a = 0, b;
    while (a < text.len && (text.ptr[a] == ' ' || text.ptr[a] == '\t')) {
        a++;
    }
    if (a == text.len || text.ptr[a] != '#' || !isCode(uiTextPos(line, (int)a))) {
        return DIRECTIVE_NONE;
    }
    for (a++; a < text.len && (text.ptr[a] == ' ' || text.ptr[a] == '\t'); a++) {
    }
    for (b = a; b < text.len && UINameMatch::isNameByte(text.ptr[b]); b++) {
    }
    for (size_t k = 0; k < CORE_ARRAY_COUNT(DIRECTIVES); k++) {
        if (strlen(DIRECTIVES[k].name) == b - a &&
            memcmp(DIRECTIVES[k].name, text.ptr + a, b - a) == 0) {
            return DIRECTIVES[k].kind;
        }
    }
    return DIRECTIVE_NONE;
}

/* The conditional around the range's lines: the branch it is in (between the directives
 * before and after it), then the whole #if ... #endif. */
void UICodeScan::conditional(UITextPos from, UITextPos to, bool ends)
{
    int first = from.line, last = to.line, open = -1, close = -1, top = -1, bottom = -1;
    int depth = 0, line, d;
    if (last > first && to.column == 0) {
        last--;
    }
    if (ends) {
        d = directive(first);
        first += d == DIRECTIVE_OPEN || d == DIRECTIVE_BRANCH ? 1 : 0;
        d = directive(last);
        last -= d == DIRECTIVE_CLOSE || d == DIRECTIVE_BRANCH ? 1 : 0;
    }
    for (line = first - 1; line >= 0 && first - line <= MAX_LINES && open < 0; line--) {
        d = directive(line);
        if (d == DIRECTIVE_CLOSE) {
            depth++;
        } else if (depth > 0 && d == DIRECTIVE_OPEN) {
            depth--;
        } else if (depth == 0 && d != DIRECTIVE_NONE) {
            top = top < 0 ? line : top;   /* the branch's directive */
            open = d == DIRECTIVE_OPEN ? line : -1;
        }
    }
    depth = 0;
    for (line = last + 1; line < _text.lineCount() && line - last <= MAX_LINES && close < 0;
         line++) {
        d = directive(line);
        if (d == DIRECTIVE_OPEN) {
            depth++;
        } else if (depth > 0 && d == DIRECTIVE_CLOSE) {
            depth--;
        } else if (depth == 0 && d != DIRECTIVE_NONE) {
            bottom = bottom < 0 ? line : bottom;
            close = d == DIRECTIVE_CLOSE ? line : -1;
        }
    }
    if (open < 0 || close < 0) {
        return;
    }
    if (bottom - top > 1) {
        Range branch = { uiTextPos(top + 1, 0),
                         uiTextPos(bottom - 1, _text.lineLength(bottom - 1)) };
        consider(from, to, trimmed(branch, false));
    }
    Range whole = { uiTextPos(open, 0), uiTextPos(close, _text.lineLength(close)) };
    consider(from, to, trimmed(whole, false));
}

bool UICodeScan::extend(UITextPos from, UITextPos to, UITextSelection *out)
{
    Range     all, within;
    UITextPos open, close;
    int       last = _text.lineCount() - 1;

    _found = false;
    all.from = uiTextPos(0, 0);
    all.to = uiTextPos(last, _text.lineLength(last));
    within = all;
    word(from, to);
    token(from, to);
    lines(from, to);
    if (enclosing(from, to, &open, &close)) {
        Range inner = { after(open), close }, whole = { open, after(close) };
        consider(from, to, trimmed(inner, false));
        consider(from, to, inner);
        consider(from, to, whole);
        within = inner;
    }
    statement(from, to, within);
    conditional(from, to, false);
    conditional(from, to, true);
    consider(from, to, all);
    if (!_found) {
        return false;
    }
    out->anchor = _best.from;
    out->cursor = _best.to;
    return true;
}
