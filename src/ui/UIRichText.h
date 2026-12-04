/*
 * ui/UIRichText.h - What a page of text with links shows (D-090: a help topic): blocks, one
 * under another, each a paragraph (its words wrapped to the width shown) or a line of code
 * (never cut), indented by some characters; each a run of pieces of text, each in a role of
 * the theme and maybe a link. The first blocks may stay at the top while the rest scrolls (a
 * page's links to go back and where it is: pinTop). UIRichTextView lays it out and shows it.
 *
 * A link is a number the caller gives (what it leads to is the caller's); a piece of text
 * with a number of 0 or more is part of that link, consecutive pieces with the same number
 * one link.
 *
 * Ownership: owns copies of everything. Thread-safety: none.
 */
#ifndef UI_RICH_TEXT_H
#define UI_RICH_TEXT_H

#include "core/array.h"
#include "core/str.h"
#include "ui/UITheme.h"

class UIRichText {
public:
    /* A piece of a block: bytes [begin, end) of text(), in `role`; `target` >= 0: a link. */
    struct Span {
        size_t begin, end;
        UIRole role;
        int    target;
    };
    struct Block {
        int  firstSpan, spanCount;
        int  indent;   /* characters */
        bool code;     /* never cut, not wrapped */
        bool bullet;   /* a list's item: "• " at the indent, its lines after it */
    };

    UIRichText();
    ~UIRichText();

    void clear();
    /* Starts a paragraph, indented by `indent` characters. */
    void paragraph(int indent = 0);
    /* Starts a line of code, indented by `indent` characters. */
    void code(int indent = 0);
    /* Starts an item of a list: a paragraph after "• " at `indent`, its lines below its text. */
    void item(int indent = 0);
    /* An empty line. */
    void blank() { paragraph(); }
    /* The blocks so far stay at the top, not scrolled with the rest. */
    void pinTop() { _pinned = blockCount(); }
    int  pinnedBlocks() const { return _pinned; }
    /* Text at the end of the block started last (one is started if none was), in `role`; a
     * link to `target` when it is 0 or more. */
    void add(const char *text, size_t len, UIRole role, int target = -1);
    void add(const char *text, UIRole role, int target = -1);
    /* Bytes at the end of the block started last, each in its own role (`roles`, one per
     * byte: code colored by a lexer). */
    void addRoles(const char *text, size_t len, const UIRole *roles);

    int          blockCount() const { return (int)_blocks.count; }
    const Block &block(int i) const { return *CORE_ARRAY_AT(&_blocks, Block, (size_t)i); }
    const Span  &span(int i) const { return *CORE_ARRAY_AT(&_spans, Span, (size_t)i); }
    const char  *text() const { return _text.data != NULL ? _text.data : ""; }

private:
    CoreStrBuf _text;
    CoreArray  _spans;    /* Span */
    CoreArray  _blocks;   /* Block */
    int        _pinned;   /* the first blocks, at the top */

    void start(int indent, bool code, bool bullet);

    UIRichText(const UIRichText &);
    UIRichText &operator=(const UIRichText &);
};

#endif /* UI_RICH_TEXT_H */
