#include "ide/help/IDEHelpBook.h"

#include <stdio.h>
#include <string.h>

/* ---- The book --------------------------------------------------------------------- */

IDEHelpBook::IDEHelpBook()
    : _title(""), _languages(""), _tools(""), _platforms(""), _description(""), _forms(""),
      _shelf(""), _place(PLACE_LAST), _ignoreCase(false)
{
    core_arena_init(&_strings, 16384);
    core_array_init(&_topics, sizeof(IDEHelpTopic));
    core_array_init(&_params, sizeof(IDEHelpParam));
    core_array_init(&_members, sizeof(int));
    core_array_init(&_sections, sizeof(const char *));
}

IDEHelpBook::~IDEHelpBook()
{
    core_arena_fini(&_strings);
    core_array_fini(&_topics);
    core_array_fini(&_params);
    core_array_fini(&_members);
    core_array_fini(&_sections);
}

const char *IDEHelpBook::keep(CoreStr text)
{
    return text.len == 0 ? "" : core_arena_strndup(&_strings, text.ptr, text.len);
}

/* Whether `id` is one of the ' '-separated words of `list`. */
static bool inWords(const char *list, const char *id)
{
    size_t      n = strlen(id);
    const char *p = list;
    while (*p) {
        size_t w = strcspn(p, " ");
        if (w == n && strncmp(p, id, n) == 0) {
            return true;
        }
        p += w;
        while (*p == ' ') {
            p++;
        }
    }
    return false;
}

bool IDEHelpBook::forLanguage(const char *id) const
{
    return inWords(_languages, id);
}

bool IDEHelpBook::forTool(const char *id) const
{
    return id[0] && inWords(_tools, id);
}

bool IDEHelpBook::forPlatform(const char *id) const
{
    return id[0] && inWords(_platforms, id);
}

bool IDEHelpBook::fits(const char *tool, const char *platform) const
{
    return (!tool[0] || !_tools[0] || forTool(tool)) &&
           (!platform[0] || !_platforms[0] || forPlatform(platform));
}

bool IDEHelpBook::firstLanguage(const char *id) const
{
    size_t n = strlen(id);
    return strncmp(_languages, id, n) == 0 && (_languages[n] == 0 || _languages[n] == ' ');
}

int IDEHelpBook::addSection(const char *title)
{
    const char *kept = keep(core_str_from_cstr(title));
    core_array_append(&_sections, &kept);
    return (int)_sections.count - 1;
}

int IDEHelpBook::addTopic(CoreStr name)
{
    IDEHelpTopic t;
    t.name = keep(name);
    t.detail = t.also = t.syntax = t.text = t.returns = t.example = t.forms = "";
    t.where = t.see = t.file = "";
    t.line = 0;
    t.section = (int)_sections.count - 1;
    t.firstParam = (int)_params.count;
    t.paramCount = 0;
    t.firstMember = (int)_members.count;
    t.memberCount = 0;
    core_array_append(&_topics, &t);
    return (int)_topics.count - 1;
}

void IDEHelpBook::addParam(CoreStr name, CoreStr text)
{
    IDEHelpParam p;
    p.name = keep(name);
    p.text = keep(text);
    core_array_append(&_params, &p);
    CORE_ARRAY_AT(&_topics, IDEHelpTopic, _topics.count - 1)->paramCount++;
}

void IDEHelpBook::addMember(int topic, int member)
{
    IDEHelpTopic &t = topicAt(topic);
    CORE_ASSERT(t.memberCount == 0 || t.firstMember + t.memberCount == (int)_members.count);
    if (t.memberCount == 0) {
        t.firstMember = (int)_members.count;
    }
    core_array_append(&_members, &member);
    t.memberCount++;
}

bool IDEHelpBook::same(CoreStr a, CoreStr b) const
{
    if (a.len != b.len) {
        return false;
    }
    for (size_t i = 0; i < a.len; i++) {
        char x = a.ptr[i], y = b.ptr[i];
        if (_ignoreCase) {
            x = (char)(x >= 'A' && x <= 'Z' ? x - 'A' + 'a' : x);
            y = (char)(y >= 'A' && y <= 'Z' ? y - 'A' + 'a' : y);
        }
        if (x != y) {
            return false;
        }
    }
    return true;
}

bool IDEHelpBook::nextListed(const char **p, CoreStr *name)
{
    const char *at = *p;
    if (*at == 0) {
        return false;
    }
    size_t n = strcspn(at, ",");
    *name = core_str_make(at, n);
    while (name->len > 0 && name->ptr[0] == ' ') {
        *name = core_str_make(name->ptr + 1, name->len - 1);
    }
    while (name->len > 0 && name->ptr[name->len - 1] == ' ') {
        name->len--;
    }
    *p = at + n + (at[n] == ',');
    return true;
}

bool IDEHelpBook::names(const IDEHelpTopic &t, CoreStr name) const
{
    CoreStr     other;
    const char *p = t.also;
    if (same(core_str_from_cstr(t.name), name)) {
        return true;
    }
    while (nextListed(&p, &other)) {
        if (same(other, name)) {
            return true;
        }
    }
    return false;
}

void IDEHelpBook::named(CoreStr name, CoreArray *out) const
{
    for (int i = 0; i < topicCount(); i++) {
        if (names(topic(i), name)) {
            core_array_append(out, &i);
        }
    }
}

int IDEHelpBook::declared(const char *file, CoreStr name) const
{
    for (int i = 0; i < topicCount(); i++) {
        if (core_str_eq_cstr(name, topic(i).name) && strcmp(topic(i).file, file) == 0) {
            return i;
        }
    }
    return -1;
}

/* ---- Reading a book ----------------------------------------------------------------- */

/* What a line's first word is. */
enum HelpWord {
    WORD_BOOK,
    WORD_LANGUAGES,
    WORD_SECTION,
    WORD_TOPIC,
    WORD_DETAIL,
    WORD_WHERE,
    WORD_SEE,
    WORD_TEXT,
    WORD_SYNTAX,
    WORD_PARAM,
    WORD_RETURNS,
    WORD_EXAMPLE,
    WORD_IGNORECASE,
    WORD_FORMS,
    WORD_ALSO,
    WORD_TOOLS,
    WORD_PLATFORMS,
    WORD_SHELF,
    WORD_PLACE
};

/* How each word is written: with a value after it on its line, with lines indented after it
 * (code or paragraphs), only in a topic. */
enum {
    HELP_VALUE = 1,
    HELP_BLOCK = 2,
    HELP_CODE = 4,
    HELP_TOPIC = 8
};

static const struct {
    const char *word;
    HelpWord    id;
    unsigned    form;
} WORDS[] = {
    { "book", WORD_BOOK, HELP_VALUE },
    { "languages", WORD_LANGUAGES, HELP_VALUE },
    { "section", WORD_SECTION, HELP_VALUE },
    { "topic", WORD_TOPIC, HELP_VALUE },
    { "detail", WORD_DETAIL, HELP_VALUE | HELP_TOPIC },
    { "where", WORD_WHERE, HELP_BLOCK | HELP_TOPIC },
    { "see", WORD_SEE, HELP_VALUE | HELP_TOPIC },
    { "text", WORD_TEXT, HELP_BLOCK },
    { "syntax", WORD_SYNTAX, HELP_BLOCK | HELP_CODE | HELP_TOPIC },
    { "param", WORD_PARAM, HELP_VALUE | HELP_BLOCK | HELP_TOPIC },
    { "returns", WORD_RETURNS, HELP_BLOCK | HELP_TOPIC },
    { "example", WORD_EXAMPLE, HELP_BLOCK | HELP_CODE | HELP_TOPIC },
    { "ignorecase", WORD_IGNORECASE, 0 },
    { "forms", WORD_FORMS, HELP_VALUE },
    { "also", WORD_ALSO, HELP_VALUE | HELP_TOPIC },
    { "tools", WORD_TOOLS, HELP_VALUE },
    { "platforms", WORD_PLATFORMS, HELP_VALUE },
    { "shelf", WORD_SHELF, HELP_VALUE },
    { "place", WORD_PLACE, HELP_VALUE },
};

enum { INDENT = 4 };

struct IDEHelpBook::Reader {
    IDEHelpBook &book;
    const char  *at, *end;
    const char  *file;
    int          line;    /* of the line read last, from 1 */
    int          wordLine;   /* of the word being read */
    int          topic;   /* the topic being read; -1 */
    CoreError   *err;

    Reader(IDEHelpBook &b, const char *text, size_t length, const char *f, CoreError *e)
        : book(b), at(text), end(text + length), file(f), line(0), wordLine(0), topic(-1),
          err(e)
    {
    }

    bool fail(const char *why, const char *what)
    {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "%s:%d: %s%s", file, wordLine, why, what);
        return false;
    }

    /* The next line, without its end; false at the end of the text. */
    bool next(CoreStr *out)
    {
        if (at >= end) {
            return false;
        }
        const char *e = (const char *)memchr(at, '\n', (size_t)(end - at));
        size_t      n = e ? (size_t)(e - at) : (size_t)(end - at);
        *out = core_str_make(at, n);
        while (out->len > 0 && (out->ptr[out->len - 1] == '\r' || out->ptr[out->len - 1] == ' ' ||
                                out->ptr[out->len - 1] == '\t')) {
            out->len--;
        }
        at += e ? n + 1 : n;
        line++;
        return true;
    }

    /* Whether the next line belongs to a block: blank or indented. */
    bool blockGoesOn() const
    {
        const char *p = at;
        int         spaces = 0;
        if (at >= end) {
            return false;
        }
        while (p < end && *p == ' ' && spaces < INDENT) {
            p++, spaces++;
        }
        return spaces == INDENT || p >= end || *p == '\n' || *p == '\r';
    }

    /* Whether a line of paragraphs (less the block's indent) is a figure's: indented again. */
    static bool figureLine(CoreStr l)
    {
        return l.len > INDENT && strncmp(l.ptr, "    ", INDENT) == 0;
    }

    /* The lines indented after a word: code as written (less the indent), or paragraphs (lines
     * joined by spaces, a blank line between two: '\n'; a list's item, a line from "- ", a
     * paragraph of its own; a figure's lines, indented again, as written less both indents,
     * each a paragraph of its own after a tab). */
    CoreStr block(bool code, CoreStrBuf *out)
    {
        CoreStr l;
        size_t  blanks = 0;
        bool    figure = false;
        core_strbuf_clear(out);
        while (blockGoesOn() && next(&l)) {
            if (l.len == 0) {
                blanks++;
                continue;
            }
            l = core_str_make(l.ptr + INDENT, l.len - INDENT);
            bool inFigure = !code && figureLine(l);
            bool item = !code && l.len > 2 && l.ptr[0] == '-' && l.ptr[1] == ' ';
            if (out->len > 0) {
                if (code) {
                    for (size_t i = 0; i <= blanks; i++) {
                        core_strbuf_append_char(out, '\n');
                    }
                } else {
                    for (size_t i = 0; inFigure && figure && i < blanks; i++) {
                        core_strbuf_append_cstr(out, "\n\t");   /* a figure's empty line */
                    }
                    core_strbuf_append_char(out, blanks > 0 || inFigure || figure || item ? '\n'
                                                                                         : ' ');
                }
            }
            if (inFigure) {
                core_strbuf_append_char(out, '\t');
                l = core_str_make(l.ptr + INDENT, l.len - INDENT);
            } else if (!code) {
                while (l.len > 0 && l.ptr[0] == ' ') {
                    l = core_str_make(l.ptr + 1, l.len - 1);
                }
            }
            core_strbuf_append(out, l.ptr, l.len);
            figure = inFigure;
            blanks = 0;
        }
        return core_strbuf_view(out);
    }

    /* Sets a topic's field once. */
    bool setOnce(const char **field, CoreStr value, const char *word)
    {
        if ((*field)[0]) {
            return fail("twice in a topic: ", word);
        }
        *field = book.keep(value);
        return true;
    }

    bool apply(HelpWord id, const char *word, CoreStr value, CoreStr block)
    {
        IDEHelpTopic *t = topic >= 0 ? &book.topicAt(topic) : NULL;
        char          text[200];
        switch (id) {
        case WORD_BOOK:
            if (book._title[0] || topic >= 0 || book.sectionCount() > 0) {
                return fail("'book' is the first line", "");
            }
            book._title = book.keep(value);
            return true;
        case WORD_LANGUAGES: book._languages = book.keep(value); return true;
        case WORD_SECTION:
            snprintf(text, sizeof(text), "%.*s", (int)value.len, value.ptr);
            book.addSection(text);
            return true;
        case WORD_TOPIC: topic = book.addTopic(value); return true;
        case WORD_DETAIL: return setOnce(&t->detail, value, word);
        case WORD_WHERE: return setOnce(&t->where, block, word);
        case WORD_SEE: return setOnce(&t->see, value, word);
        case WORD_TEXT:
            if (t == NULL) {
                return setOnceBook(block);
            }
            return setOnce(&t->text, block, word);
        case WORD_SYNTAX: return setOnce(&t->syntax, block, word);
        case WORD_PARAM: book.addParam(value, block); return true;
        case WORD_RETURNS: return setOnce(&t->returns, block, word);
        case WORD_EXAMPLE: return setOnce(&t->example, block, word);
        case WORD_IGNORECASE: book._ignoreCase = true; return true;
        case WORD_FORMS: book._forms = book.keep(value); return true;
        case WORD_ALSO: return setOnce(&t->also, value, word);
        case WORD_TOOLS: book._tools = book.keep(value); return true;
        case WORD_PLATFORMS: book._platforms = book.keep(value); return true;
        case WORD_SHELF: book._shelf = book.keep(value); return true;
        case WORD_PLACE: return number(value, &book._place);
        }
        return false;
    }

    bool number(CoreStr value, int *out)
    {
        int n = 0;
        for (size_t i = 0; i < value.len; i++) {
            if (value.ptr[i] < '0' || value.ptr[i] > '9' || n > 100000) {
                return fail("not a number: ", "place");
            }
            n = n * 10 + (value.ptr[i] - '0');
        }
        *out = n;
        return true;
    }

    bool setOnceBook(CoreStr block)
    {
        if (book._description[0]) {
            return fail("twice in a book: ", "text");
        }
        book._description = book.keep(block);
        return true;
    }

    bool read()
    {
        CoreStr    l;
        CoreStrBuf buf;
        bool       ok = true;
        core_strbuf_init(&buf);
        while (ok && next(&l)) {
            if (l.len == 0 || l.ptr[0] == '#') {
                continue;
            }
            wordLine = line;
            ok = readWord(l, &buf);
        }
        core_strbuf_fini(&buf);
        if (ok && !book._title[0]) {
            wordLine = 1;
            ok = fail("no 'book' line", "");
        }
        return ok;
    }

    bool readWord(CoreStr l, CoreStrBuf *buf)
    {
        size_t  w = 0;
        CoreStr value, block = core_str_make("", 0);
        char    word[24];
        while (w < l.len && l.ptr[w] != ' ') {
            w++;
        }
        snprintf(word, sizeof(word), "%.*s", (int)w, l.ptr);
        value = core_str_make(l.ptr + w, l.len - w);
        while (value.len > 0 && value.ptr[0] == ' ') {
            value = core_str_make(value.ptr + 1, value.len - 1);
        }
        if (l.ptr[0] == ' ') {
            return fail("indented, but after no word that takes it", "");
        }
        for (size_t i = 0; i < CORE_ARRAY_COUNT(WORDS); i++) {
            if (strcmp(WORDS[i].word, word) != 0) {
                continue;
            }
            if ((WORDS[i].form & HELP_TOPIC) && topic < 0) {
                return fail("before any topic: ", word);
            }
            if ((WORDS[i].form & HELP_VALUE) ? value.len == 0 : value.len > 0) {
                return fail((WORDS[i].form & HELP_VALUE) ? "nothing after " : "something after ",
                            word);
            }
            if (WORDS[i].form & HELP_BLOCK) {
                block = this->block((WORDS[i].form & HELP_CODE) != 0, buf);
                if (block.len == 0) {
                    return fail("nothing indented after ", word);
                }
            }
            return apply(WORDS[i].id, word, value, block);
        }
        return fail("unknown word: ", word);
    }
};

bool IDEHelpBook::parse(const char *text, size_t length, const char *file, CoreError *err)
{
    Reader r(*this, text, length, file, err);
    return r.read();
}
