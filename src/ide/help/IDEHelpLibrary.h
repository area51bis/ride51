/*
 * ide/help/IDEHelpLibrary.h - Every book of the help (D-090): those written by hand, the
 * files of data/help/ (*.help, in the order of their names), and those the IDE makes (the Z51
 * library's, IDEHelpZ51); where a name's topic is.
 *
 * Ownership: owns its books. Thread-safety: UI thread only.
 */
#ifndef IDE_HELP_HELP_LIBRARY_H
#define IDE_HELP_HELP_LIBRARY_H

#include "ide/help/IDEHelpBook.h"

/* A topic: its book and its index there. */
struct IDEHelpRef {
    int book;
    int topic;
};

class IDEHelpLibrary {
public:
    IDEHelpLibrary();
    ~IDEHelpLibrary();

    /* Reads every book of directory `dir` (data/help/), after those it has; false with why
     * (a missing directory, a book that cannot be read): the IDE's own files (D-078). */
    bool load(const char *dir, CoreError *err);
    /* Adds a book (owned). */
    void addBook(IDEHelpBook *book);

    int                bookCount() const { return (int)_books.count; }
    const IDEHelpBook &book(int i) const
    {
        return **CORE_ARRAY_AT(&_books, IDEHelpBook *, (size_t)i);
    }
    IDEHelpBook       &bookAt(int i) { return **CORE_ARRAY_AT(&_books, IDEHelpBook *, (size_t)i); }
    const IDEHelpTopic &topic(const IDEHelpRef &ref) const
    {
        return book(ref.book).topic(ref.topic);
    }

    /* The topics named `name` in the books for language `language` (every book: NULL),
     * appended to `out` (IDEHelpRef), in the books' order. */
    void named(CoreStr name, const char *language, CoreArray *out) const;
    /* The topic of the name `name` that `file` declares (a library's; the path normalized,
     * core_path_normalize, as the books keep it); false: none. */
    bool declared(const char *file, CoreStr name, IDEHelpRef *out) const;
    /* Where [[name]] in book `from` leads: its own topic of that name, else the first of any
     * book's; false: none. */
    bool link(int from, CoreStr name, IDEHelpRef *out) const;

private:
    CoreArray _books;   /* IDEHelpBook *, owned */

    IDEHelpLibrary(const IDEHelpLibrary &);
    IDEHelpLibrary &operator=(const IDEHelpLibrary &);
};

#endif /* IDE_HELP_HELP_LIBRARY_H */
