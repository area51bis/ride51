/*
 * ui/text/UICompletions.h - What may complete the word at the cursor of a
 * code editor (04 §2, D-047): the candidates a language service offers
 * (UICodeAssist), each with what it shows (its name, a dimmed tail such
 * as the parameters, its type at the right, the colour of its kind) and
 * what accepting it inserts.
 *
 * The candidates replace the bytes of the line from start() to the
 * cursor (the word typed so far). The service adds them unfiltered; the
 * popup filters and orders them as the word grows (UINameMatch). finish()
 * keeps one candidate per name: the first by rank.
 *
 * Ownership: owns copies of every string. Thread-safety: none.
 */
#ifndef UI_TEXT_COMPLETIONS_H
#define UI_TEXT_COMPLETIONS_H

#include "core/arena.h"
#include "core/array.h"
#include "core/str.h"
#include "ui/text/UITextLexer.h"

struct UICompletion {
    const char *label;    /* the name */
    uint32_t    labelLength;
    const char *tail;     /* shown after the name, dimmed: "(int x, int y)"; "" */
    const char *detail;   /* shown at the right: "int"; "" */
    const char *insert;   /* what accepting puts in place of the word */
    int         caret;    /* where the cursor goes in `insert`, in bytes */
    UITokenKind kind;     /* its colour and badge */
    int         rank;     /* lower first among names that match alike */
    int         order;    /* when it was added */
};

class UICompletions {
public:
    UICompletions();
    ~UICompletions();

    void clear();
    /* The first byte of the word the candidates replace. */
    void setStart(int column) { _start = column; }
    int  start() const { return _start; }

    /* Adds a candidate; `insert` empty inserts the label, the cursor
     * after it; `caret` < 0: at the end of `insert`. */
    void add(CoreStr label, CoreStr tail, CoreStr detail, CoreStr insert, int caret,
             UITokenKind kind, int rank);
    /* Sorts by name and keeps the first of each by rank. */
    void finish();

    int                 count() const { return (int)_items.count; }
    const UICompletion &at(int i) const { return *CORE_ARRAY_AT(&_items, UICompletion, (size_t)i); }

private:
    CoreArena _strings;
    CoreArray _items;   /* UICompletion */
    int       _start;

    const char *keep(CoreStr text);
    static int  compare(const void *a, const void *b);

    UICompletions(const UICompletions &);
    UICompletions &operator=(const UICompletions &);
};

#endif /* UI_TEXT_COMPLETIONS_H */
