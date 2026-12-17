/*
 * ui/text/UICodeFolds.h - Code folding (04 §2, D-119): the blocks of a
 * text that can be folded, which of them are, and the rows the text shows
 * in then (UITextRows).
 *
 * A language finds where blocks open and close in each line (UITextFolder,
 * from its lexer's tokens: brackets, block comments, #if and #endif, an
 * assembler's MACRO and ENDM...); an opening and the next closing of the
 * same kind make a region (a closing without its opening is left out, and
 * those opened inside a region and never closed go with it). A region
 * folds from its first line's end: the lines after it are hidden, up to
 * the one before its closing when the closing starts its line (the "}"
 * stays shown, as VS Code's), else up to the closing's line. A region of
 * no hidden line is not one. Folded regions inside a folded region stay
 * folded under it.
 *
 * Kept in step with the edits: the marks of every line are kept with the
 * lexer state it started in; an edit makes its lines stale, and refresh
 * lexes again from the first of them until a line past them starts in the
 * state it had (the rest of the text keeps its marks), then pairs the
 * marks (no lexing), unless those lexed again are as they were and no
 * line came or went: typing in a line costs that line. Until then the
 * hidden lines move with the edits: an edit inside hidden lines unfolds
 * their region. The folded regions are
 * kept by their first line, so they stay folded while it is edited.
 *
 * Ownership: does not own the buffer, the lexer or the folder.
 * Thread-safety: none.
 */
#ifndef UI_TEXT_CODE_FOLDS_H
#define UI_TEXT_CODE_FOLDS_H

#include "ui/text/UITextBuffer.h"
#include "ui/text/UITextLexer.h"
#include "ui/text/UITextRows.h"

/* Where a block opens or closes in a line. */
struct UIFoldMark {
    int  column;   /* byte of the line */
    int  kind;     /* a closing closes the last opening of its kind */
    bool open;
};

/* What a language gives the editor to fold its code. */
class UITextFolder {
public:
    virtual ~UITextFolder();
    /* The marks of `line` (UIFoldMark, in their order) appended to `marks`: its lexer's
     * `count` tokens, the state it started in (`state`) and ended in (`end`). */
    virtual void foldMarks(CoreStr line, int state, int end, const UIToken *tokens, int count,
                           CoreArray *marks) const = 0;
};

/* A block that can be folded: from `first`'s end, lines first + 1 to `last` hidden. */
struct UIFoldRegion {
    int  first;
    int  last;
    int  close;       /* the line it closes in (`last`, or the one after) */
    bool collapsed;
};

class UICodeFolds : public UITextRows {
public:
    UICodeFolds();
    virtual ~UICodeFolds();

    /* What finds the blocks (NULL either: none); every region unfolds. */
    void setLanguage(const UITextLexer *lexer, const UITextFolder *folder,
                     const UITextBuffer &buffer);
    bool enabled() const { return _lexer != NULL && _folder != NULL; }
    /* After `change` was made to the buffer. */
    void update(const UITextChange &change);
    /* The regions brought up to the text; false when they were already. */
    bool refresh(const UITextBuffer &buffer);

    int                 count() const { return (int)_regions.count; }
    const UIFoldRegion &region(int index) const;
    /* The widest region whose first line is `line`, or -1. */
    int                 at(int line) const;
    /* The narrowest region `line` is in (from its first line to the one it closes in), or -1. */
    int                 around(int line) const;
    void                setCollapsed(int index, bool collapsed);
    /* Every region folded, or none. */
    void                setAll(bool collapsed);
    /* Unfolds the regions that hide `line`; false when none did. */
    bool                show(int line);
    /* Whether `line` is hidden. */
    bool                hidden(int line) const;
    /* The last line of `line`'s row (the end of the hidden lines after it). */
    int                 rowEnd(int line) const;

    virtual int rowCount() const;
    virtual int rowOfLine(int line) const;
    virtual int lineOfRow(int row) const;

private:
    struct Line {
        int state;   /* the lexer state it starts in; -1: stale */
        int marks;   /* how many of _marks are its */
    };
    /* A mark as pairing needs it. */
    struct Mark {
        int  kind;
        bool open;
        bool startsLine;   /* a closing with only blanks before it */
    };
    struct Hidden {
        int first, last;   /* lines */
        int before;        /* lines hidden by the runs before it */
    };

    const UITextLexer  *_lexer;
    const UITextFolder *_folder;
    CoreArray           _lines;      /* Line per line of the text */
    CoreArray           _marks;      /* Mark, the lines' in order */
    CoreArray           _regions;    /* UIFoldRegion, by first line, the widest first */
    CoreArray           _collapsed;  /* int: first lines of the folded regions, in order */
    CoreArray           _hidden;     /* Hidden: the runs of hidden lines, in order */
    CoreArray           _tokens;     /* UIToken: a line being lexed */
    CoreArray           _found;      /* UIFoldMark: a line's, as its folder finds them */
    CoreArray           _fresh;      /* Mark: the lines lexed again */
    int                 _staleFrom;  /* lines [_staleFrom, _staleTo) are stale */
    int                 _staleTo;
    bool                _moved;      /* lines came or went since the marks were paired */
    bool                _unfolded;   /* ... or folded lines were edited */

    UICodeFolds(const UICodeFolds &);
    UICodeFolds &operator=(const UICodeFolds &);

    int  marksBefore(int line) const;
    /* False when the marks are as they were. */
    bool relex(const UITextBuffer &buffer);
    void pair();
    void fold();
    /* The hidden runs again from the folded regions. */
    void hide();
    /* The hidden run `line` is in or after: the last one starting at or before it, or -1. */
    int  runAt(int line) const;
};

#endif /* UI_TEXT_CODE_FOLDS_H */
