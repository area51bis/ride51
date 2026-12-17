/*
 * ide/help/IDEHelpBook.h - A book of the help (D-090): its topics, each what one name of a
 * language or a library is, as Borland C++'s help told it: its syntax, what it does, its
 * parameters, what it gives, where it exists, an example and the topics to see too; the
 * book's sections, which its contents list.
 *
 * Books written by hand are files of data/help/ (one a book, UTF-8) in this format, line by
 * line; what is indented by 4 spaces after a word that takes it is that word's:
 *
 *   # a comment            (at the start of a line)
 *   book Z51 language      the book's title (the first line that is no comment)
 *   languages z51          the languages whose words its topics are (IDELanguages' ids):
 *                          F1 in their documents looks in it
 *   text                   the book's description (before the first topic), or a topic's
 *       Paragraphs: lines joined, a blank line between two. [[name]] links to the
 *       topic of that name (the book's own first, then any book's); [[name|text]] shows
 *       the text.
 *       - An item of a list: a paragraph of its own from "- ", its next lines indented
 *         as its text (joined to it); after the list, a blank line.
 *           A figure: lines indented again, shown as written (a diagram, a table) on
 *           code's background; in the topic's text, each such line after a tab.
 *   section Statements     the topics after it are under this title in the contents
 *   topic while            a topic: the name it documents
 *   detail ZX Spectrum     what tells it from other topics of the same name
 *   syntax                 code: its lines as written
 *       while condition { statements }
 *   param condition        a parameter and what it is (paragraphs, as text)
 *       ...
 *   returns                what it gives (paragraphs)
 *   example                code that uses it
 *   where                  where it exists: machines, toolchains (paragraphs)
 *   see for, loop, repeat  other topics, ',' between (links)
 *   also defb, byte        the other ways the same thing is written (db, defb and byte are
 *                          one directive), ',' between: its heading shows them, F1, links and
 *                          the Index find it by them. Something else, however near, has a
 *                          topic of its own (#undef is not #define), linked by `see`
 *   tools sjasmplus        (a book's) the tools it is about (IDEToolInfo ids): F1 in a file
 *                          one of them builds prefers its topics to another book's; a file
 *                          another tool builds never sees them
 *   platforms msx          (a book's) the platforms it is about (IDEToolchains' ids): F1 in
 *                          a file built for one of them prefers its topics (a port of two
 *                          machines: the project's machine's); a file built for another
 *                          platform never sees them
 *   shelf Z80 assembly     (a book's) where Contents lists it: under that title, with the
 *   place 20               other books of the shelf, in the order of their places (a shelf's
 *                          books together: the shelves follow their first book)
 *   ignorecase             (a book's) its names are found whatever their case (LDIR, ldir)
 *   forms z80              (a book's) each topic named as an instruction of that processor
 *                          shows its forms, made from the processor's own tables (z80, x86,
 *                          6502, 65816, 68000, sm83: IDEHelpZ80, IDEHelpX86, IDEHelp6502,
 *                          IDEHelp65816, IDEHelp68000, IDEHelpSm83)
 *
 * Books made by the IDE (the Z51 library's, from its /// comments: IDEHelpZ51) fill one
 * through the same calls; their topics may also say the file and line that declare them, and
 * the topics listed under them (a module's names).
 *
 * Ownership: owns copies of every string. Thread-safety: none; a book once made may be read
 * from any thread.
 */
#ifndef IDE_HELP_HELP_BOOK_H
#define IDE_HELP_HELP_BOOK_H

#include "core/arena.h"
#include "core/array.h"
#include "core/status.h"
#include "core/str.h"

/* Strings are never NULL ("" when there is nothing). Paragraphs are '\n'-separated, the lines
 * of code too. */
struct IDEHelpTopic {
    const char *name;
    const char *detail;
    const char *also;          /* other names, ','-separated */
    const char *syntax;
    const char *text;
    const char *returns;
    const char *example;
    const char *forms;         /* an instruction's forms (IDEHelpZ80): a header, a row a form */
    const char *where;
    const char *see;
    const char *file;          /* the file that declares it (a library's); "" */
    int         line;          /* there, from 0 */
    int         section;       /* -1: none */
    int         firstParam, paramCount;
    int         firstMember, memberCount;   /* topics listed under it (a module's names) */
};

struct IDEHelpParam {
    const char *name;
    const char *text;
};

class IDEHelpBook {
public:
    enum { PLACE_LAST = 1000000 };   /* a book without `place`: after the others */

    IDEHelpBook();
    ~IDEHelpBook();

    /* Reads a book of data/help/ (`file` names it in errors); false with why (file:line). */
    bool parse(const char *text, size_t length, const char *file, CoreError *err);

    const char *title() const { return _title; }
    const char *description() const { return _description; }
    const char *languages() const { return _languages; }
    /* The processor whose instructions' forms its topics show ("z80"); "" none. */
    const char *forms() const { return _forms; }
    bool        ignoresCase() const { return _ignoreCase; }
    /* Where Contents lists it: its shelf's title ("" none), its place (lower first). */
    const char *shelf() const { return _shelf; }
    int         place() const { return _place; }
    void        setShelf(const char *shelf, int place)
    {
        _shelf = keep(core_str_from_cstr(shelf));
        _place = place;
    }
    /* Whether F1 in a document of language `id` looks in it; whether `id` is its first
     * language (the one it is written for: Z80's instructions for Z80 assembly, not Z51). */
    bool        forLanguage(const char *id) const;
    bool        firstLanguage(const char *id) const;
    /* Whether it is about tool `id` (IDEToolInfo's; "": none). */
    bool        forTool(const char *id) const;
    /* Whether it is about platform `id` ("": none). */
    bool        forPlatform(const char *id) const;
    /* Whether its topics may be about a file built by `tool` for `platform` ("": unknown):
     * each of them, unknown, among those it names, or it names none. */
    bool        fits(const char *tool, const char *platform) const;

    int                 topicCount() const { return (int)_topics.count; }
    const IDEHelpTopic &topic(int i) const
    {
        return *CORE_ARRAY_AT(&_topics, IDEHelpTopic, (size_t)i);
    }
    const IDEHelpParam &param(int i) const
    {
        return *CORE_ARRAY_AT(&_params, IDEHelpParam, (size_t)i);
    }
    /* Topic `topic`'s `i`th member (a topic of this book). */
    int         member(const IDEHelpTopic &topic, int i) const
    {
        return *CORE_ARRAY_AT(&_members, int, (size_t)(topic.firstMember + i));
    }
    int         sectionCount() const { return (int)_sections.count; }
    const char *section(int i) const
    {
        return *CORE_ARRAY_AT(&_sections, const char *, (size_t)i);
    }

    /* The topics named `name` (by their name or another, `also`; any case when the book
     * ignores it), appended to `out` (int), in the book's order. */
    void named(CoreStr name, CoreArray *out) const;
    /* The next name of a ','-separated list (`also`, `see`) from `*p`, without its blanks;
     * false at its end. */
    static bool nextListed(const char **p, CoreStr *name);
    /* Whether topic `t` is named `name` so. */
    bool names(const IDEHelpTopic &t, CoreStr name) const;
    /* The topic declared by `file` named `name`; -1: none. */
    int  declared(const char *file, CoreStr name) const;

    /* Making a book. */
    const char   *keep(CoreStr text);
    void          setTitle(const char *title) { _title = keep(core_str_from_cstr(title)); }
    void          setLanguages(const char *ids) { _languages = keep(core_str_from_cstr(ids)); }
    void          setDescription(const char *text)
    {
        _description = keep(core_str_from_cstr(text));
    }
    int           addSection(const char *title);
    /* A topic named `name` (kept), everything else empty, in the last section added. */
    int           addTopic(CoreStr name);
    IDEHelpTopic &topicAt(int i) { return *CORE_ARRAY_AT(&_topics, IDEHelpTopic, (size_t)i); }
    /* Adds a parameter to the last topic added. */
    void          addParam(CoreStr name, CoreStr text);
    /* Topic `member` listed under topic `topic`: members are added a topic's at a time. */
    void          addMember(int topic, int member);

private:
    CoreArena   _strings;
    CoreArray   _topics;     /* IDEHelpTopic */
    CoreArray   _params;     /* IDEHelpParam */
    CoreArray   _members;    /* int */
    CoreArray   _sections;   /* const char * */
    const char *_title;
    const char *_languages;  /* ' '-separated */
    const char *_tools;      /* ' '-separated */
    const char *_platforms;  /* ' '-separated */
    const char *_description;
    const char *_forms;
    const char *_shelf;
    int         _place;
    bool        _ignoreCase;

    struct Reader;
    bool same(CoreStr a, CoreStr b) const;

    IDEHelpBook(const IDEHelpBook &);
    IDEHelpBook &operator=(const IDEHelpBook &);
};

#endif /* IDE_HELP_HELP_BOOK_H */
