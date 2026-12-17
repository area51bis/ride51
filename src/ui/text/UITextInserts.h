/*
 * ui/text/UITextInserts.h - Lines shown after a line that are not the
 * text's (04 §2, D-121): what an #include or an embed puts in, opened in
 * its place. The rows of another UITextRows (the folds), with an
 * insertion's lines in rows of their own after its line's row; one after
 * a hidden line is not shown, and shows again with its line.
 *
 * An insertion is a copy of a text, split at its line breaks (a "\r"
 * before one dropped), with the lexer state each of its lines starts in
 * when a lexer is given. Insertions move with the edits of the lines
 * before them; one whose line is removed goes.
 *
 * The rows are worked out from the other rows on each call, insertion by
 * insertion: as cheap as those for the few a person opens.
 *
 * Ownership: owns the copies; not the other rows or the lexer.
 * Thread-safety: none.
 */
#ifndef UI_TEXT_TEXT_INSERTS_H
#define UI_TEXT_TEXT_INSERTS_H

#include "ui/text/UITextBuffer.h"
#include "ui/text/UITextLexer.h"
#include "ui/text/UITextRows.h"

class UITextInserts : public UITextRows {
public:
    explicit UITextInserts(const UITextRows &rows);
    virtual ~UITextInserts();

    /* `text` shown after `line` (from 0), lexed by `lexer` (NULL: none); replaces one there. */
    void add(int line, CoreStr text, const UITextLexer *lexer);
    /* The insertion after `line` taken away; false: none. */
    bool remove(int line);
    void clear();
    /* Whether `line` has an insertion, and whether it is `text`. */
    bool has(int line) const { return find(line) >= 0; }
    bool shows(int line, CoreStr text) const;
    int  count() const { return (int)_inserts.count; }
    int  lineAt(int i) const;
    /* The insertions after an edit's lines move with them; those of lines it removed go. */
    void update(const UITextChange &change);
    /* The widest of the insertions' lines in columns, tabs `tab` wide. */
    int  widest(int tab) const;
    /* An inserted row's line: its text, its lexer state (-1 without a lexer); false for a
     * line's own row. */
    bool insertedLine(int row, CoreStr *text, int *state) const;
    /* An inserted row's place: the line it follows, and its line among the insertion's (from
     * 0); false for a line's own row. */
    bool insertedAt(int row, int *line, int *index) const;
    /* The row of line `index` of `line`'s insertion; -1 when it has none, or it is hidden. */
    int  rowOfInserted(int line, int index) const;

    virtual int  rowCount() const;
    virtual int  rowOfLine(int line) const;
    virtual int  lineOfRow(int row) const;
    virtual bool insertedText(int row, CoreStr *text) const;
    virtual int  ownRow(int row, bool after) const;

private:
    struct Insert {
        int        line;
        char      *text;
        size_t     length;
        CoreArray  starts;   /* size_t: each line's first byte, and the text's end after */
        CoreArray  states;   /* int: each line's lexer state; empty without a lexer */
        int        lines;
    };
    const UITextRows &_rows;
    CoreArray         _inserts;   /* Insert, by line */
    CoreArray         _tokens;    /* UIToken: lexing an insertion */
    mutable int       _widest;    /* widest()'s, -1 when not known */
    mutable int       _widestTab;

    int  find(int line) const;
    /* The row of insertion i's line among the other rows; -1 when that line is hidden. */
    int  shownRow(int i) const;
    /* Insertion i and its row's line among its own (-1 when `row` is a line's own row); the
     * inserted rows before `row` into *before. */
    int  at(int row, int *line, int *before) const;
    static void drop(Insert *insert);
    UITextInserts(const UITextInserts &);
    UITextInserts &operator=(const UITextInserts &);
};

#endif /* UI_TEXT_TEXT_INSERTS_H */
