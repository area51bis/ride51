/*
 * ide/lang/IDESpecLexer.cpp - The lexer driven by descriptors (see the
 * header).
 */
#include "ide/lang/IDESpecLexer.h"

#include <string.h>

enum { MAX_WORD = 32 };

static bool isLetter(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || (c & 0x80);
}

static bool isDigit(char c)
{
    return c >= '0' && c <= '9';
}

static bool isHexDigit(char c)
{
    return isDigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

static bool in(const char *set, char c)
{
    return set && c != '\0' && strchr(set, c) != NULL;
}

static bool startsWith(CoreStr line, size_t at, const char *prefix)
{
    size_t n = strlen(prefix);
    return at + n <= line.len && memcmp(line.ptr + at, prefix, n) == 0;
}

/* One line being lexed: where its tokens go, and what the last token
 * says about the next name. */
struct IDESpecLexer::Line {
    CoreStr    line;
    CoreArray *tokens;
    bool       typeNext;     /* after "struct": a type */
    bool       memberNext;   /* after "." or "->": a member */
    bool       embedNext;    /* after the embed word: its '{' opens a block in the other
                                language */

    /* Plain text needs no token. */
    void add(size_t start, size_t end, UITokenKind kind) const
    {
        if (tokens && end > start && kind != UI_TOKEN_TEXT) {
            UIToken *t = (UIToken *)core_array_push(tokens);
            t->start = (int)start;
            t->length = (int)(end - start);
            t->kind = kind;
        }
    }
};

IDESpecLexer::IDESpecLexer(const IDELexerSpec &spec) : _spec(spec)
{
    const char *const *p;
    int                c;

    for (c = 0; c < 256; c++) {
        char ch = (char)c;
        _classes[c] = (unsigned char)((in(spec.quotes, ch) ? IS_QUOTE : 0) |
                                      (in(spec.operators, ch) ? IS_OPERATOR : 0) |
                                      (in(spec.numberPrefixes, ch) ? NUMBER_PREFIX : 0));
        if (isLetter(ch) || in(spec.identifierStart, ch)) {
            _classes[c] |= STARTS_WORD | IN_WORD;
        }
        if (isDigit(ch)) {
            _classes[c] |= IN_WORD;
        }
    }
    for (p = spec.lineComments; p && *p; p++) {
        _classes[(unsigned char)(*p)[0]] |= CAN_COMMENT;
    }
    if (spec.blockOpen) {
        _classes[(unsigned char)spec.blockOpen[0]] |= CAN_COMMENT;
    }
#ifndef NDEBUG
    size_t k, i;
    for (k = 0; k < spec.keywordSets; k++) {
        const IDEKeywords &set = spec.keywords[k];
        for (i = 0; i < set.count; i++) {
            const char *w;
            CORE_ASSERT(i == 0 || strcmp(set.words[i - 1], set.words[i]) < 0);
            for (w = set.words[i]; !spec.caseSensitive && *w; w++) {
                CORE_ASSERT(!(*w >= 'A' && *w <= 'Z'));
            }
        }
    }
#endif
}

UITokenKind IDESpecLexer::keywordKind(const char *word, size_t length) const
{
    char   folded[MAX_WORD + 1];
    size_t i, k;

    if (length == 0 || length > MAX_WORD) {
        return UI_TOKEN_TEXT;
    }
    for (i = 0; i < length; i++) {
        char c = word[i];
        folded[i] = !_spec.caseSensitive && c >= 'A' && c <= 'Z' ? (char)(c + 32) : c;
    }
    folded[length] = '\0';
    for (k = 0; k < _spec.keywordSets; k++) {
        const IDEKeywords &set = _spec.keywords[k];
        size_t             lo = 0, hi = set.count;
        while (lo < hi) {
            size_t mid = (lo + hi) / 2;
            int    cmp = strcmp(folded, set.words[mid]);
            if (cmp == 0) {
                return set.kind;
            }
            if (cmp < 0) {
                hi = mid;
            } else {
                lo = mid + 1;
            }
        }
    }
    return UI_TOKEN_TEXT;
}

/* The end of a string that started before `from` with quote `q`, or the
 * line's end; `*open` tells whether it goes on to the next line. */
static size_t stringEnd(const IDELexerSpec &spec, CoreStr line, size_t from, char q, bool *open)
{
    size_t j = from;

    *open = false;
    while (j < line.len) {
        if (spec.escape && line.ptr[j] == spec.escape) {
            if (j + 1 == line.len) {
                *open = true;   /* escaped line break: it goes on */
                return line.len;
            }
            j += 2;
        } else if (line.ptr[j] == q) {
            return j + 1;
        } else {
            j++;
        }
    }
    return line.len;
}

/* The end of a block comment from `from`, or (size_t)-1 if it goes on. */
static size_t blockEnd(const IDELexerSpec &spec, CoreStr line, size_t from)
{
    size_t j;
    for (j = from; j < line.len; j++) {
        if (startsWith(line, j, spec.blockClose)) {
            return j + strlen(spec.blockClose);
        }
    }
    return (size_t)-1;
}

static bool lineCommentAt(const IDELexerSpec &spec, CoreStr line, size_t at)
{
    const char *const *p;
    for (p = spec.lineComments; p && *p; p++) {
        if (startsWith(line, at, *p)) {
            return true;
        }
    }
    return false;
}

/* "REM" (any case) as a word at `at`: a batch comment. */
static bool isRem(CoreStr line, size_t at)
{
    static const char REM[] = "rem";
    size_t            k;
    if (at + 3 > line.len || (at + 3 < line.len && line.ptr[at + 3] != ' ')) {
        return false;
    }
    for (k = 0; k < 3; k++) {
        if ((line.ptr[at + k] | 0x20) != REM[k]) {
            return false;
        }
    }
    return true;
}

/* Batch variables: %1, %%i, %name%. */
static size_t batchVariable(CoreStr line, size_t i)
{
    size_t j = i + 1;
    if (j < line.len && (isDigit(line.ptr[j]) || line.ptr[j] == '*')) {
        return j + 1;
    }
    if (j < line.len && line.ptr[j] == '%') {
        return j + 1 < line.len && isLetter(line.ptr[j + 1]) ? j + 2 : j + 1;
    }
    while (j < line.len && line.ptr[j] != '%' && line.ptr[j] != ' ') {
        j++;
    }
    return j < line.len && line.ptr[j] == '%' ? j + 1 : i + 1;
}

/* ---- Names --------------------------------------------------------------- */

static size_t skipSpaces(CoreStr line, size_t at)
{
    while (at < line.len && (line.ptr[at] == ' ' || line.ptr[at] == '\t')) {
        at++;
    }
    return at;
}

/* NAMES_IN_CAPITALS: two characters or more, a capital, no small letter. */
static bool allCapitals(const char *w, size_t n)
{
    size_t i;
    bool   capital = false;
    for (i = 0; i < n; i++) {
        if (w[i] >= 'a' && w[i] <= 'z') {
            return false;
        }
        capital = capital || (w[i] >= 'A' && w[i] <= 'Z');
    }
    return capital && n >= 2;
}

static bool inList(const char *const *list, const char *w, size_t n)
{
    for (; list && *list; list++) {
        if (strlen(*list) == n && memcmp(*list, w, n) == 0) {
            return true;
        }
    }
    return false;
}

/* The length of a member operator at `at` (".", "->"), or 0. */
size_t IDESpecLexer::memberAt(CoreStr line, size_t at) const
{
    const char *const *m;
    for (m = _spec.members; m && *m; m++) {
        if (startsWith(line, at, *m)) {
            return strlen(*m);
        }
    }
    return 0;
}

/* The kind of a name that is no keyword, from where it stands. */
UITokenKind IDESpecLexer::nameKind(const Line &lx, size_t start, size_t end) const
{
    const char *w = lx.line.ptr + start;
    size_t      n = end - start, next = skipSpaces(lx.line, end);
    bool        caps = _spec.capitalConstants && allCapitals(w, n);
    size_t      suffix = _spec.typeSuffix ? strlen(_spec.typeSuffix) : 0;

    if (lx.typeNext) {
        return UI_TOKEN_TYPE;
    }
    if (_spec.calls && next < lx.line.len && lx.line.ptr[next] == '(') {
        return caps ? UI_TOKEN_CONSTANT : UI_TOKEN_FUNCTION;   /* a macro called */
    }
    if (lx.memberNext) {
        return UI_TOKEN_FIELD;
    }
    if (caps) {
        return UI_TOKEN_CONSTANT;
    }
    if (suffix > 0 && n > suffix && memcmp(w + n - suffix, _spec.typeSuffix, suffix) == 0) {
        return UI_TOKEN_TYPE;
    }
    return UI_TOKEN_TEXT;
}

/* ---- Strings ------------------------------------------------------------- */

/* The end of the escape at `at` ("\n", "\x1F", "\033"). */
static size_t escapeEnd(CoreStr line, size_t at, size_t end)
{
    size_t j = at + 2;
    char   c = line.ptr[at + 1];
    if (c == 'x') {
        while (j < end && isHexDigit(line.ptr[j])) {
            j++;
        }
    } else if (c >= '0' && c <= '7') {
        while (j < end && j < at + 4 && line.ptr[j] >= '0' && line.ptr[j] <= '7') {
            j++;
        }
    }
    return CORE_MIN(j, end);
}

/* The end of a printf conversion at `at` ("%%", "%-08.3lf", "%*d"), or 0. */
static size_t formatEnd(CoreStr line, size_t at, size_t end)
{
    static const char *const LENGTHS[] = { "hh", "ll", "h", "l", "L", "z", "j", "t", NULL };
    const char *const       *l;
    size_t                   j = at + 1;

    if (j < end && line.ptr[j] == '%') {
        return j + 1;
    }
    while (j < end && in("-+ #0", line.ptr[j])) {
        j++;
    }
    while (j < end && (isDigit(line.ptr[j]) || line.ptr[j] == '*')) {
        j++;
    }
    if (j < end && line.ptr[j] == '.') {
        j++;
        while (j < end && (isDigit(line.ptr[j]) || line.ptr[j] == '*')) {
            j++;
        }
    }
    for (l = LENGTHS; *l; l++) {
        if (startsWith(line, j, *l)) {
            j += strlen(*l);
            break;
        }
    }
    return j < end && in("diouxXeEfFgGaAcspn", line.ptr[j]) ? j + 1 : 0;
}

/* A string from `start` to `end`, its escapes and conversions apart. */
void IDESpecLexer::addString(Line &lx, size_t start, size_t end, char quote) const
{
    CoreStr line = lx.line;
    size_t  from = start, j = start;

    while (j < end) {
        size_t e = 0;
        if (_spec.escape && line.ptr[j] == _spec.escape && j + 1 < end) {
            e = escapeEnd(line, j, end);
        } else if (_spec.formats && quote == '"' && line.ptr[j] == '%') {
            e = formatEnd(line, j, end);
        }
        if (e > j) {
            lx.add(from, j, UI_TOKEN_STRING);
            lx.add(j, e, UI_TOKEN_ESCAPE);
            from = j = e;
        } else {
            j++;
        }
    }
    lx.add(from, end, UI_TOKEN_STRING);
}

/* ---- Lines --------------------------------------------------------------- */

/* A directive line from `at` ('#'): the directive and what it names (the
 * file of #include <...>, the macro of #define), then code. */
int IDESpecLexer::lexDirective(Line &lx, size_t at) const
{
    CoreStr line = lx.line;
    size_t  word = skipSpaces(line, at + 1), end = word, i;

    while (end < line.len && (classOf(line.ptr[end]) & IN_WORD)) {
        end++;
    }
    lx.add(at, end, UI_TOKEN_PREPROCESSOR);
    i = skipSpaces(line, end);
    if (end - word == 7 && memcmp(line.ptr + word, "include", 7) == 0 && i < line.len &&
        line.ptr[i] == '<') {
        const char *close = (const char *)memchr(line.ptr + i, '>', line.len - i);
        size_t      stop = close ? (size_t)(close - line.ptr) + 1 : line.len;
        lx.add(i, stop, UI_TOKEN_STRING);
        i = stop;
    } else if (end - word == 6 && memcmp(line.ptr + word, "define", 6) == 0 &&
               i < line.len && (classOf(line.ptr[i]) & STARTS_WORD)) {
        size_t j = i + 1;
        while (j < line.len && (classOf(line.ptr[j]) & IN_WORD)) {
            j++;
        }
        lx.add(i, j, UI_TOKEN_CONSTANT);
        i = j;
    }
    return lexCode(lx, i, true);
}

/* Code from `i` to the line's end; returns the state it ends in (a
 * directive line ending with '\' goes on). */
int IDESpecLexer::lexCode(Line &lx, size_t i, bool directive) const
{
    CoreStr line = lx.line;
    size_t  end = line.len;

    while (i < line.len) {
        char     c = line.ptr[i];
        unsigned cls = classOf(c);
        if (((cls & CAN_COMMENT) && lineCommentAt(_spec, line, i)) ||
            (i == 0 && _spec.columnComment != 0 && c == _spec.columnComment)) {
            lx.add(i, line.len, UI_TOKEN_COMMENT);
            return STATE_PLAIN;
        }
        if ((cls & CAN_COMMENT) && _spec.blockOpen && startsWith(line, i, _spec.blockOpen)) {
            size_t close = blockEnd(_spec, line, i + strlen(_spec.blockOpen));
            if (close == (size_t)-1) {
                lx.add(i, line.len, UI_TOKEN_COMMENT);
                return STATE_BLOCK;
            }
            lx.add(i, close, UI_TOKEN_COMMENT);
            i = close;
            continue;
        }
        if (cls & IS_QUOTE) {
            bool   open;
            size_t stop = stringEnd(_spec, line, i + 1, c, &open);
            addString(lx, i, stop, c);
            lx.typeNext = lx.memberNext = false;
            if (open) {
                return STATE_STRING + (int)(strchr(_spec.quotes, c) - _spec.quotes);
            }
            i = stop;
        } else if (isDigit(c) || ((cls & NUMBER_PREFIX) && i + 1 < line.len &&
                                  isHexDigit(line.ptr[i + 1]))) {
            size_t j = i + 1;
            while (j < line.len && ((classOf(line.ptr[j]) & IN_WORD) || line.ptr[j] == '.')) {
                j++;
            }
            lx.add(i, j, UI_TOKEN_NUMBER);
            lx.typeNext = lx.memberNext = false;
            i = j;
        } else if (_spec.batch && c == '%') {
            size_t j = batchVariable(line, i);
            lx.add(i, j, UI_TOKEN_REGISTER);
            i = j;
        } else if (cls & STARTS_WORD) {
            size_t      j = i + 1;
            UITokenKind kind;
            while (j < line.len && (classOf(line.ptr[j]) & IN_WORD)) {
                j++;
            }
            kind = keywordKind(line.ptr + i, j - i);
            if (_spec.labels && kind == UI_TOKEN_TEXT && j < line.len && line.ptr[j] == ':') {
                lx.add(i, j + 1, UI_TOKEN_LABEL);
                i = j + 1;
                continue;
            }
            if (_spec.labels && kind == UI_TOKEN_TEXT && i == 0) {
                kind = UI_TOKEN_LABEL;
            }
            if (kind == UI_TOKEN_TEXT) {
                kind = nameKind(lx, i, j);
            }
            if (kind == UI_TOKEN_TEXT && _spec.names) {
                kind = UI_TOKEN_NAME;
            }
            lx.add(i, j, kind);
            lx.typeNext = kind == UI_TOKEN_KEYWORD && inList(_spec.typeIntroducers,
                                                             line.ptr + i, j - i);
            lx.memberNext = false;
            lx.embedNext = lx.embedNext || (kind == UI_TOKEN_KEYWORD && _spec.embedWord &&
                                            strlen(_spec.embedWord) == j - i &&
                                            strncmp(_spec.embedWord, line.ptr + i, j - i) == 0);
            i = j;
        } else if (cls & IS_OPERATOR) {
            size_t m = memberAt(line, i);
            lx.add(i, i + (m ? m : 1), UI_TOKEN_OPERATOR);
            lx.typeNext = false;
            lx.memberNext = m > 0;
            if (c == '{' && lx.embedNext && _spec.embedded) {
                return lexEmbedded(lx, i + 1, 0);
            }
            i += m ? m : 1;
        } else {
            i++;
        }
    }
    while (end > 0 && (line.ptr[end - 1] == ' ' || line.ptr[end - 1] == '\t')) {
        end--;
    }
    return directive && end > 0 && line.ptr[end - 1] == '\\' ? STATE_PREPROCESSOR : STATE_PLAIN;
}

/* The other language's tokens up to the '}' that closes the block (none inside its comments or
 * strings), then this language's again. */
int IDESpecLexer::lexEmbedded(Line &lx, size_t i, int state) const
{
    const UITextLexer *other = _spec.embedded();
    CoreArray          inner;
    size_t             close = lx.line.len, k, p;
    int                after;

    core_array_init(&inner, sizeof(UIToken));
    after = other->lexLine(core_str_make(lx.line.ptr + i, lx.line.len - i), state, &inner);
    for (p = i; p < lx.line.len && close == lx.line.len; p++) {
        bool quoted = false;
        for (k = 0; k < inner.count && lx.line.ptr[p] == '}'; k++) {
            const UIToken *t = CORE_ARRAY_AT(&inner, UIToken, k);
            size_t         a = i + (size_t)t->start;
            quoted = quoted || ((t->kind == UI_TOKEN_COMMENT || t->kind == UI_TOKEN_STRING) &&
                                p >= a && p < a + (size_t)t->length);
        }
        if (lx.line.ptr[p] == '}' && !quoted) {
            close = p;
        }
    }
    for (k = 0; k < inner.count; k++) {
        const UIToken *t = CORE_ARRAY_AT(&inner, UIToken, k);
        size_t         a = i + (size_t)t->start;
        lx.add(a, CORE_MIN(a + (size_t)t->length, close), t->kind);
    }
    core_array_fini(&inner);
    if (close == lx.line.len) {
        return STATE_EMBEDDED + after;
    }
    lx.add(close, close + 1, UI_TOKEN_OPERATOR);
    lx.typeNext = lx.memberNext = lx.embedNext = false;
    return lexCode(lx, close + 1, false);
}

int IDESpecLexer::lexLine(CoreStr line, int state, CoreArray *tokens) const
{
    Line   lx;
    size_t i = 0, first;

    lx.line = line;
    lx.tokens = tokens;
    lx.typeNext = lx.memberNext = lx.embedNext = false;
    if (state >= STATE_EMBEDDED && _spec.embedded) {
        return lexEmbedded(lx, 0, state - STATE_EMBEDDED);
    }
    if (state == STATE_BLOCK) {
        i = blockEnd(_spec, line, 0);
        if (i == (size_t)-1) {
            lx.add(0, line.len, UI_TOKEN_COMMENT);
            return STATE_BLOCK;
        }
        lx.add(0, i, UI_TOKEN_COMMENT);
    } else if (state == STATE_PREPROCESSOR) {
        return lexCode(lx, 0, true);
    } else if (state >= STATE_STRING && _spec.quotes) {
        bool open;
        char quote = _spec.quotes[state - STATE_STRING];
        i = stringEnd(_spec, line, 0, quote, &open);
        addString(lx, 0, i, quote);
        if (open) {
            return state;
        }
    }
    first = skipSpaces(line, 0);
    if (i == 0 && first < line.len) {
        char c = line.ptr[first];
        if (_spec.preprocessor && c == _spec.preprocessor) {
            return lexDirective(lx, first);
        }
        if (_spec.batch && (startsWith(line, first, "::") || isRem(line, first))) {
            lx.add(first, line.len, UI_TOKEN_COMMENT);
            return STATE_PLAIN;
        }
        if (_spec.batch && c == ':') {
            size_t j = first + 1;
            while (j < line.len && line.ptr[j] != ' ') {
                j++;
            }
            lx.add(first, j, UI_TOKEN_LABEL);
            i = j;
        }
        if (_spec.ini && c == '[') {
            const char *close = (const char *)memchr(line.ptr + first, ']', line.len - first);
            i = close ? (size_t)(close - line.ptr) + 1 : line.len;
            lx.add(first, i, UI_TOKEN_KEYWORD);
        } else if (_spec.ini && !lineCommentAt(_spec, line, first)) {
            const char *eq = (const char *)memchr(line.ptr + first, '=', line.len - first);
            if (eq) {
                size_t end = (size_t)(eq - line.ptr);
                while (end > first && line.ptr[end - 1] == ' ') {
                    end--;
                }
                lx.add(first, end, UI_TOKEN_TYPE);
                lx.add((size_t)(eq - line.ptr), (size_t)(eq - line.ptr) + 1, UI_TOKEN_OPERATOR);
                i = (size_t)(eq - line.ptr) + 1;
            }
        }
    }
    return lexCode(lx, i, false);
}

/* ---- Folding (D-119) ------------------------------------------------------------ */

/* The kinds of marks: a block comment, a pair of brackets (+ its index), a group of words. */
enum { FOLD_COMMENT = 1, FOLD_BRACKETS = 2, FOLD_WORDS = 64 };

static void addMark(CoreArray *marks, size_t column, int kind, bool open)
{
    UIFoldMark m;
    m.column = (int)column;
    m.kind = kind;
    m.open = open;
    core_array_append(marks, &m);
}

bool IDESpecLexer::folds() const
{
    return _spec.blockOpen != NULL || _spec.foldBrackets != NULL || _spec.foldWords != NULL;
}

bool IDESpecLexer::foldWord(CoreStr line, const UIToken &token, UIFoldMark *mark) const
{
    char               word[32];
    size_t             n = 0, i;
    const IDEFoldWord *w;
    if (token.kind != UI_TOKEN_DIRECTIVE && token.kind != UI_TOKEN_PREPROCESSOR) {
        return false;
    }
    for (i = 0; i < (size_t)token.length; i++) {   /* "#  if" is "#if" */
        char c = line.ptr[token.start + i];
        if (c == ' ' || c == '\t') {
            continue;
        }
        if (n + 1 >= sizeof(word)) {
            return false;
        }
        word[n++] = _spec.caseSensitive || c < 'A' || c > 'Z' ? c : (char)(c + 32);
    }
    word[n] = 0;
    for (w = _spec.foldWords; w && w->word; w++) {
        if (strcmp(w->word, word) == 0) {
            mark->column = token.start;
            mark->kind = FOLD_WORDS + w->group;
            mark->open = w->open;
            return true;
        }
    }
    return false;
}

/* A block comment closes where its end is, before the line's other marks, and opens where
 * its last comment starts, after them. */
void IDESpecLexer::foldMarks(CoreStr line, int state, int end, const UIToken *tokens, int count,
                             CoreArray *marks) const
{
    bool comment = _spec.blockOpen != NULL;
    int  i;

    if (comment && state == STATE_BLOCK && end != STATE_BLOCK) {
        size_t after = blockEnd(_spec, line, 0);
        if (after != (size_t)-1) {
            addMark(marks, after - strlen(_spec.blockClose), FOLD_COMMENT, false);
        }
    }
    for (i = 0; i < count; i++) {
        const UIToken &t = tokens[i];
        UIFoldMark     m;
        if (t.kind == UI_TOKEN_OPERATOR && _spec.foldBrackets) {
            int k;
            for (k = 0; k < t.length; k++) {
                const char *b = strchr(_spec.foldBrackets, line.ptr[t.start + k]);
                if (b != NULL && *b != 0) {
                    int pair = (int)(b - _spec.foldBrackets);
                    addMark(marks, (size_t)(t.start + k), FOLD_BRACKETS + pair / 2,
                            pair % 2 == 0);
                }
            }
        } else if (foldWord(line, t, &m)) {
            if (_spec.labels && !m.open && i == 1 && tokens[0].kind == UI_TOKEN_LABEL) {
                m.column = tokens[i - 1].start;   /* "main ENDP": the statement's start */
            }
            core_array_append(marks, &m);
        }
    }
    if (comment && state != STATE_BLOCK && end == STATE_BLOCK) {
        for (i = count - 1; i >= 0 && tokens[i].kind != UI_TOKEN_COMMENT; i--) {
        }
        if (i >= 0) {
            addMark(marks, (size_t)tokens[i].start, FOLD_COMMENT, true);
        }
    }
}
