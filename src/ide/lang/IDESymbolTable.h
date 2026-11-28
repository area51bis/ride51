/*
 * ide/lang/IDESymbolTable.h - Names and what they are (D-046): the
 * symbols an analysis found in a file (its types, functions, macros,
 * constants, global variables), as token kinds the editor colours.
 *
 * Built by adding names in any order, then sealed (sorted) once; looked
 * up by binary search. A name added twice keeps the kind added first
 * (a file's own declarations come before what its headers say).
 *
 * Ownership: the table owns copies of its names (in an arena).
 * Thread-safety: none; a sealed table may be read from any thread.
 */
#ifndef IDE_LANG_SYMBOL_TABLE_H
#define IDE_LANG_SYMBOL_TABLE_H

#include "core/arena.h"
#include "core/array.h"
#include "ui/text/UITextLexer.h"

class IDESymbolTable {
public:
    IDESymbolTable();
    ~IDESymbolTable();

    void clear();
    void add(CoreStr name, UITokenKind kind);
    /* Every symbol of `other` (sealed or not). */
    void addAll(const IDESymbolTable &other);
    /* Sorts; needed before find(). */
    void seal();
    /* The kind of `name`; false if it is not there. */
    bool find(CoreStr name, UITokenKind *kind) const;
    int  count() const { return (int)_entries.count; }

private:
    struct Entry {
        const char *name;
        uint32_t    length;
        uint32_t    order;   /* when it was added: the first one wins */
        UITokenKind kind;
    };

    CoreArena _names;
    CoreArray _entries;   /* Entry */
    bool      _sealed;

    static int compare(const void *a, const void *b);

    IDESymbolTable(const IDESymbolTable &);
    IDESymbolTable &operator=(const IDESymbolTable &);
};

#endif /* IDE_LANG_SYMBOL_TABLE_H */
