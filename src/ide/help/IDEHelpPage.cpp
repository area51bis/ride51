#include "ide/help/IDEHelpPage.h"

#include "ide/lang/IDELanguages.h"
#include "ui/text/UITokenStyle.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const UIRole TEXT = UI_ROLE_EDITOR_FG;
static const UIRole DIM = UI_ROLE_SYNTAX_COMMENT;
static const UIRole HEADING = UI_ROLE_HELP_HEADING;
static const UIRole LINK = UI_ROLE_HELP_LINK;

enum { INDENT = 2 };

IDEHelpPlace IDEHelpPlace::contents()
{
    IDEHelpPlace p = { CONTENTS, -1, -1 };
    return p;
}

IDEHelpPlace IDEHelpPlace::ofShelf(int book)
{
    IDEHelpPlace p = { SHELF, book, -1 };
    return p;
}

IDEHelpPlace IDEHelpPlace::ofSection(int book, int section)
{
    IDEHelpPlace p = { SECTION, book, section };
    return p;
}

IDEHelpPlace IDEHelpPlace::ofBook(int book)
{
    IDEHelpPlace p = { BOOK, book, -1 };
    return p;
}

IDEHelpPlace IDEHelpPlace::ofTopic(const IDEHelpRef &ref)
{
    IDEHelpPlace p = { TOPIC, ref.book, ref.topic };
    return p;
}

bool IDEHelpPlace::equals(const IDEHelpPlace &other) const
{
    return kind == other.kind && book == other.book && topic == other.topic;
}

IDEHelpPage::IDEHelpPage() : _library(NULL), _out(NULL)
{
    core_array_init(&_targets, sizeof(Target));
}

IDEHelpPage::~IDEHelpPage()
{
    core_array_fini(&_targets);
}

int IDEHelpPage::addTarget(Action action, const IDEHelpPlace &place, const char *copy)
{
    Target t;
    t.action = action;
    t.place = place;
    t.copy = copy;
    core_array_append(&_targets, &t);
    return (int)_targets.count - 1;
}

void IDEHelpPage::link(const char *text, Action action, const IDEHelpPlace &place,
                       const char *copy)
{
    _out->add(text, LINK, addTarget(action, place, copy));
}

/* "◄ Back   Forward ►   Contents   Index": the way back and forward only when there is one. */
void IDEHelpPage::navigation(bool back, bool forward)
{
    _out->paragraph();
    if (back) {
        link("\xE2\x97\x84 Back", BACK);
    } else {
        _out->add("\xE2\x97\x84 Back", DIM);
    }
    _out->add("   ", TEXT);
    if (forward) {
        link("Forward \xE2\x96\xBA", FORWARD);
    } else {
        _out->add("Forward \xE2\x96\xBA", DIM);
    }
    _out->add("   ", TEXT);
    link("Contents", GO, IDEHelpPlace::contents());
    _out->add("   ", TEXT);
    link("Index", INDEX);
    _out->blank();
    _out->pinTop();   /* the way around stays at the top (with where the page is) */
}

/* A topic's heading: its name and the other ways it is written ("db · defb · byte"), and
 * dimmed beside it what tells it apart. */
void IDEHelpPage::heading(const IDEHelpTopic &t, const char *beside)
{
    CoreStr     other;
    const char *p = t.also;
    _out->paragraph();
    _out->add(t.name, HEADING);
    while (IDEHelpBook::nextListed(&p, &other)) {
        _out->add(" \xC2\xB7 ", DIM);   /* · */
        _out->add(other.ptr, other.len, HEADING);
    }
    if (beside != NULL && beside[0]) {
        _out->add("  ", TEXT);
        _out->add(beside, DIM);
    }
}

/* A heading, and dimmed beside it what tells it apart. */
void IDEHelpPage::heading(const char *text, const char *beside)
{
    _out->paragraph();
    _out->add(text, HEADING);
    if (beside != NULL && beside[0]) {
        _out->add("  ", TEXT);
        _out->add(beside, DIM);
    }
}

/* A link to the topic [[name]] (or [[name|text]], shown as text) leads to from book `book`;
 * its text alone when none. */
void IDEHelpPage::topicLink(int book, CoreStr link)
{
    IDEHelpRef  ref;
    const char *bar = (const char *)memchr(link.ptr, '|', link.len);
    CoreStr     name = bar ? core_str_make(link.ptr, (size_t)(bar - link.ptr)) : link;
    CoreStr     shown = bar ? core_str_make(bar + 1, link.len - name.len - 1) : link;
    if (_library->link(book, name, &ref)) {
        _out->add(shown.ptr, shown.len, LINK, addTarget(GO, IDEHelpPlace::ofTopic(ref), NULL));
    } else {
        _out->add(shown.ptr, shown.len, TEXT);
    }
}

/* What a line of a text is: a paragraph, a list's item ("- "), a figure's line (a tab). */
enum TextPart { PART_NONE, PART_PARAGRAPH, PART_ITEM, PART_FIGURE };

static TextPart partOf(const char *p, const char *stop)
{
    if (*p == '\t') {
        return PART_FIGURE;
    }
    return stop - p > 2 && p[0] == '-' && p[1] == ' ' ? PART_ITEM : PART_PARAGRAPH;
}

/* Paragraphs ('\n' between two) at `indent`, their [[links]] to topics; a list's items after
 * "• "; a figure's lines as written. An empty line between two parts, not within a list or a
 * figure. */
void IDEHelpPage::paragraphs(int book, const char *text, int indent)
{
    const char *p = text;
    TextPart    before = PART_NONE;
    while (*p) {
        const char *end = strchr(p, '\n');
        const char *stop = end ? end : p + strlen(p);
        TextPart    part = partOf(p, stop);
        if (before != PART_NONE && (part != before || part == PART_PARAGRAPH)) {
            _out->blank();
        }
        before = part;
        if (part == PART_FIGURE) {
            _out->code(indent + INDENT);   /* as code is */
            _out->add(p + 1, (size_t)(stop - p - 1), TEXT);
            p = end ? end + 1 : stop;
            continue;
        }
        if (part == PART_ITEM) {
            _out->item(indent);
            p += 2;
        } else {
            _out->paragraph(indent);
        }
        while (p < stop) {
            const char *open = strstr(p, "[[");
            const char *close = open && open < stop ? strstr(open + 2, "]]") : NULL;
            if (close == NULL || close > stop) {
                _out->add(p, (size_t)(stop - p), TEXT);
                break;
            }
            _out->add(p, (size_t)(open - p), TEXT);
            topicLink(book, core_str_make(open + 2, (size_t)(close - open - 2)));
            p = close + 2;
        }
        p = end ? end + 1 : stop;
    }
}

/* Lines of code at `indent`, colored as the first language of book `book`. */
void IDEHelpPage::code(int book, const char *text, int indent)
{
    char                       id[32];
    const char                *langs = _library->book(book).languages();
    size_t                     n = strcspn(langs, " ");
    const IDELanguageService *language;
    const UITextLexer         *lexer;
    CoreArray                  roles;
    int                        state = 0;

    snprintf(id, sizeof(id), "%.*s", (int)n, langs);
    language = IDELanguages::byId(id);
    lexer = language != NULL ? language->lexer() : NULL;
    core_array_init(&roles, sizeof(UIRole));
    for (const char *p = text; *p;) {
        const char *end = strchr(p, '\n');
        CoreStr     line = core_str_make(p, end ? (size_t)(end - p) : strlen(p));
        _out->code(indent);
        if (lexer != NULL) {
            state = UITokenStyle::lineRoles(*lexer, line, state, &roles);
            _out->addRoles(line.ptr, line.len, CORE_ARRAY_DATA(&roles, UIRole));
        } else {
            _out->add(line.ptr, line.len, TEXT);
        }
        p = end ? end + 1 : p + line.len;
    }
    core_array_fini(&roles);
}

/* A book of Contents, to sort by place. */
struct ShelvedBook {
    int place;
    int book;
};

static int byPlace(const void *a, const void *b)
{
    const ShelvedBook *x = (const ShelvedBook *)a, *y = (const ShelvedBook *)b;
    return x->place != y->place ? (x->place < y->place ? -1 : 1) : x->book - y->book;
}

/* The books in the order Contents lists them (int). */
static void booksByPlace(const IDEHelpLibrary &library, CoreArray *out)
{
    CoreArray order;   /* ShelvedBook */
    core_array_init(&order, sizeof(ShelvedBook));
    for (int b = 0; b < library.bookCount(); b++) {
        ShelvedBook e = { library.book(b).place(), b };
        core_array_append(&order, &e);
    }
    qsort(CORE_ARRAY_DATA(&order, ShelvedBook), order.count, sizeof(ShelvedBook), byPlace);
    for (size_t i = 0; i < order.count; i++) {
        core_array_append(out, &CORE_ARRAY_AT(&order, ShelvedBook, i)->book);
    }
    core_array_fini(&order);
}

/* The first book of `book`'s shelf (what names the shelf in a place). */
int IDEHelpPage::shelfOf(int book) const
{
    CoreArray order;
    int       first = book;
    core_array_init(&order, sizeof(int));
    booksByPlace(*_library, &order);
    for (size_t i = 0; i < order.count; i++) {
        int b = *CORE_ARRAY_AT(&order, int, i);
        if (strcmp(_library->book(b).shelf(), _library->book(book).shelf()) == 0) {
            first = b;
            break;
        }
    }
    core_array_fini(&order);
    return first;
}

/* The shelves and their books by place (their descriptions on their pages). */
void IDEHelpPage::writeContents()
{
    CoreArray   order;   /* int */
    const char *shelf = NULL;
    heading("Contents", NULL);
    core_array_init(&order, sizeof(int));
    booksByPlace(*_library, &order);
    for (size_t i = 0; i < order.count; i++) {
        int                b = *CORE_ARRAY_AT(&order, int, i);
        const IDEHelpBook &book = _library->book(b);
        int                indent = book.shelf()[0] ? INDENT : 0;
        if (shelf == NULL || strcmp(shelf, book.shelf()) != 0) {   /* a blank line between */
            shelf = book.shelf();
            _out->blank();
            if (shelf[0]) {
                _out->paragraph(INDENT);
                _out->add(shelf, HEADING, addTarget(GO, IDEHelpPlace::ofShelf(b), NULL));
            }
        }
        _out->paragraph(INDENT + indent);
        link(book.title(), GO, IDEHelpPlace::ofBook(b));
    }
    core_array_fini(&order);
}

/* A shelf: its books by place, each with its description. */
void IDEHelpPage::writeShelf(int first)
{
    CoreArray   order;
    const char *shelf = _library->book(first).shelf();
    heading(shelf[0] ? shelf : "Contents", NULL);
    core_array_init(&order, sizeof(int));
    booksByPlace(*_library, &order);
    for (size_t i = 0; i < order.count; i++) {
        int b = *CORE_ARRAY_AT(&order, int, i);
        if (strcmp(_library->book(b).shelf(), shelf) == 0) {
            _out->blank();
            _out->paragraph(INDENT);
            link(_library->book(b).title(), GO, IDEHelpPlace::ofBook(b));
            paragraphs(b, _library->book(b).description(), 2 * INDENT);
        }
    }
    core_array_fini(&order);
}

/* Where a page of kind `page` is, each part a link to its page: the shelf, the book (but on
 * its own page), the section (on a topic's): "MS-DOS › DJGPP for DOS › Console". */
void IDEHelpPage::breadcrumb(int b, IDEHelpPlace::Kind page, int section)
{
    const IDEHelpBook &book = _library->book(b);
    static const char  SEP[] = " \xE2\x80\xBA ";   /* › */
    _out->paragraph();
    if (book.shelf()[0]) {
        link(book.shelf(), GO, IDEHelpPlace::ofShelf(shelfOf(b)));
        _out->add(SEP, DIM);
    }
    if (page == IDEHelpPlace::BOOK) {
        _out->add(book.title(), DIM);
    } else {
        link(book.title(), GO, IDEHelpPlace::ofBook(b));
    }
    if (page == IDEHelpPlace::TOPIC && section >= 0) {
        _out->add(SEP, DIM);
        link(book.section(section), GO, IDEHelpPlace::ofSection(b, section));
    }
    _out->blank();
    _out->pinTop();
}

/* The topics of a book's section, each a link, its detail beside it. */
void IDEHelpPage::topicList(int b, int section)
{
    const IDEHelpBook &book = _library->book(b);
    for (int t = 0; t < book.topicCount(); t++) {
        if (book.topic(t).section == section) {
            IDEHelpRef ref = { b, t };
            _out->paragraph(INDENT);
            link(book.topic(t).name, GO, IDEHelpPlace::ofTopic(ref));
            if (book.topic(t).detail[0]) {
                _out->add("  ", TEXT);
                _out->add(book.topic(t).detail, DIM);
            }
        }
    }
}

void IDEHelpPage::writeBook(int b)
{
    const IDEHelpBook &book = _library->book(b);
    breadcrumb(b, IDEHelpPlace::BOOK, -1);
    heading(book.title(), NULL);
    _out->blank();
    paragraphs(b, book.description(), 0);
    for (int s = 0; s < book.sectionCount(); s++) {
        _out->blank();
        _out->paragraph();
        _out->add(book.section(s), HEADING,   /* a heading, its own page's link */
                  addTarget(GO, IDEHelpPlace::ofSection(b, s), NULL));
        topicList(b, s);
    }
}

void IDEHelpPage::writeSection(int b, int section)
{
    breadcrumb(b, IDEHelpPlace::SECTION, section);
    heading(_library->book(b).section(section), NULL);
    _out->blank();
    topicList(b, section);
}

void IDEHelpPage::writeTopic(const IDEHelpRef &ref)
{
    const IDEHelpBook  &book = _library->book(ref.book);
    const IDEHelpTopic &t = book.topic(ref.topic);

    breadcrumb(ref.book, IDEHelpPlace::TOPIC, t.section);
    heading(t, t.detail);
    if (t.syntax[0]) {
        _out->blank();
        code(ref.book, t.syntax, INDENT);
    }
    if (t.text[0]) {
        _out->blank();
        paragraphs(ref.book, t.text, 0);
    }
    if (t.forms[0]) {   /* a header, then the rows as code */
        const char *rows = strchr(t.forms, '\n');
        _out->blank();
        heading("Forms", NULL);
        _out->code(INDENT);
        _out->add(t.forms, rows ? (size_t)(rows - t.forms) : strlen(t.forms), DIM);
        if (rows != NULL) {
            code(ref.book, rows + 1, INDENT);
        }
    }
    if (t.paramCount > 0) {
        _out->blank();
        heading("Parameters", NULL);
        for (int i = 0; i < t.paramCount; i++) {
            const IDEHelpParam &p = book.param(t.firstParam + i);
            _out->code(INDENT);
            _out->add(p.name, HEADING);
            paragraphs(ref.book, p.text, 2 * INDENT);
        }
    }
    if (t.returns[0]) {
        _out->blank();
        heading("Returns", NULL);
        paragraphs(ref.book, t.returns, INDENT);
    }
    if (t.example[0]) {
        _out->blank();
        heading("Example", NULL);
        _out->add("  ", TEXT);
        link("Copy", COPY, IDEHelpPlace::contents(), t.example);
        code(ref.book, t.example, INDENT);
    }
    if (t.where[0]) {
        _out->blank();
        heading("Where", NULL);
        paragraphs(ref.book, t.where, INDENT);
    }
    if (t.see[0]) {
        _out->blank();
        heading("See also", NULL);
        _out->paragraph(INDENT);
        CoreStr     name;
        const char *p = t.see;
        for (bool first = true; IDEHelpBook::nextListed(&p, &name); first = false) {
            if (!first) {
                _out->add(", ", TEXT);
            }
            topicLink(ref.book, name);
        }
    }
    if (t.memberCount > 0) {
        _out->blank();
        heading("Names", NULL);
        for (int i = 0; i < t.memberCount; i++) {
            IDEHelpRef member = { ref.book, book.member(t, i) };
            _out->paragraph(INDENT);
            link(book.topic(member.topic).name, GO, IDEHelpPlace::ofTopic(member));
        }
    }
}

void IDEHelpPage::write(const IDEHelpLibrary &library, const IDEHelpPlace &place, bool back,
                        bool forward, UIRichText *out)
{
    _library = &library;
    _out = out;
    core_array_clear(&_targets);
    out->clear();
    navigation(back, forward);
    switch (place.kind) {
    case IDEHelpPlace::CONTENTS: writeContents(); break;
    case IDEHelpPlace::SHELF: writeShelf(place.book); break;
    case IDEHelpPlace::BOOK: writeBook(place.book); break;
    case IDEHelpPlace::SECTION: writeSection(place.book, place.topic); break;
    case IDEHelpPlace::TOPIC: {
        IDEHelpRef ref = { place.book, place.topic };
        writeTopic(ref);
        break;
    }
    }
    _out = NULL;
}
