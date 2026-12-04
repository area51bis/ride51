/*
 * ide/help/IDEHelpPage.h - What the Help panel shows of a place of the help (D-090), as rich
 * text (UIRichText) with its links:
 *
 *   ◄ Back   Forward ►   Contents   Index        (Back and Forward dimmed when there is none)
 *
 *   db · defb · byte                             a topic: its names, its detail beside it
 *   while condition { statements }               the syntax, colored as its book's language
 *   Repeats the statements while ...             the text, its [[links]]
 *   Parameters      condition  what it is        each parameter
 *   Returns, Example (Copy: the example to the clipboard), Where, See also, Names (a module's)
 *
 * Below the links, where the page is, each part a link to its own page: the shelf, the book,
 * the section ("MS-DOS › DJGPP for DOS › Console"). Both stay at the top while the rest
 * scrolls (UIRichText::pinTop). The contents: the shelves and their
 * books by place (a tree of titles); a shelf: its books and their descriptions; a book: its
 * description and its sections, each with its topics; a section: its topics. A shelf's and a
 * section's titles there are headings (HELP_HEADING) that lead to their pages. Links to a
 * topic not found are shown as text.
 *
 * Ownership: owns its targets. Thread-safety: UI thread only.
 */
#ifndef IDE_HELP_HELP_PAGE_H
#define IDE_HELP_HELP_PAGE_H

#include "ide/help/IDEHelpLibrary.h"
#include "ui/UIRichText.h"
#include "ui/UIString.h"

/* A place of the help: the contents, a shelf (that of a book), a book's contents, a book's
 * section, a topic. */
struct IDEHelpPlace {
    enum Kind { CONTENTS, SHELF, BOOK, SECTION, TOPIC };
    Kind kind;
    int  book;    /* SHELF (a book of it: the shelf's first), BOOK, SECTION, TOPIC */
    int  topic;   /* TOPIC; SECTION: the section */

    static IDEHelpPlace contents();
    static IDEHelpPlace ofShelf(int book);
    static IDEHelpPlace ofBook(int book);
    static IDEHelpPlace ofSection(int book, int section);
    static IDEHelpPlace ofTopic(const IDEHelpRef &ref);
    bool equals(const IDEHelpPlace &other) const;
};

class IDEHelpPage {
public:
    /* What a link does. */
    enum Action { GO, BACK, FORWARD, INDEX, COPY };
    struct Target {
        Action       action;
        IDEHelpPlace place;   /* GO */
        const char  *copy;    /* COPY: the text (the library's) */
    };

    IDEHelpPage();
    ~IDEHelpPage();

    /* Writes `place` into `out` (emptied), with Back and Forward when there is somewhere to go. */
    void write(const IDEHelpLibrary &library, const IDEHelpPlace &place, bool back, bool forward,
               UIRichText *out);
    /* Link `target`'s (the number UIRichText gave it). */
    const Target &target(int target) const
    {
        return *CORE_ARRAY_AT(&_targets, Target, (size_t)target);
    }
    int targetCount() const { return (int)_targets.count; }

private:
    const IDEHelpLibrary *_library;
    UIRichText           *_out;
    CoreArray             _targets;   /* Target */

    int  addTarget(Action action, const IDEHelpPlace &place, const char *copy);
    void link(const char *text, Action action, const IDEHelpPlace &place = IDEHelpPlace::contents(),
              const char *copy = NULL);
    void navigation(bool back, bool forward);
    void heading(const char *text, const char *beside);
    void heading(const IDEHelpTopic &t, const char *beside);
    void paragraphs(int book, const char *text, int indent);
    void code(int book, const char *text, int indent);
    void topicLink(int book, CoreStr name);
    void writeContents();
    void writeShelf(int book);
    void writeSection(int book, int section);
    void breadcrumb(int book, IDEHelpPlace::Kind page, int section);
    void topicList(int book, int section);
    int  shelfOf(int book) const;
    void writeBook(int book);
    void writeTopic(const IDEHelpRef &ref);
};

#endif /* IDE_HELP_HELP_PAGE_H */
