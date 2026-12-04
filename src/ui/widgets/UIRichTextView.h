/*
 * ui/widgets/UIRichTextView.h - Shows a UIRichText (D-090: a help topic) at its width, with a
 * vertical scroll bar while it does not fit: paragraphs wrapped at words, each block at its
 * indent, the text in its roles on the editor's background (a panel's), code on HELP_CODE_BG
 * the whole width (as Markdown's code blocks). Code is never cut (a figure, a table): a line
 * wider than the view gives a horizontal scroll bar, the whole text scrolling across
 * (IntelliJ's Quick Documentation); paragraphs keep the width shown. The text's pinned blocks
 * (UIRichText::pinTop) stay at the top, not scrolled either way; the bars are the rest's.
 *
 * Links, as in Borland C++'s help: Tab and Shift+Tab choose the next and the one before (going
 * round), shown in the editor's selection colors and brought into view; Enter or a click on
 * one follows it: the view sends UI_NOTIFY_ACTIVATED, followed() says which (its number). The
 * pointer is a hand over a link. Up, Down, PageUp, PageDown, Home and End scroll; the wheel
 * too; Left and Right, Shift+wheel and a sideways wheel across.
 *
 * Scrolling (UIScroller, D-039): in units, so in the modern look the text slides; in the retro
 * look it moves by whole lines.
 *
 * Ownership: the view owns its text and its scroll bar. Thread-safety: UI thread only.
 */
#ifndef UI_WIDGETS_RICH_TEXT_VIEW_H
#define UI_WIDGETS_RICH_TEXT_VIEW_H

#include "ui/UIRichText.h"
#include "ui/UIScroller.h"
#include "ui/widgets/UIScrollBar.h"

class UIRichTextView : public UIWidget, private UIScrollerClient {
public:
    UIRichTextView();
    virtual ~UIRichTextView();

    /* What it shows: fill it, then textChanged(). */
    UIRichText &text() { return _text; }
    /* The text changed: laid out again, shown from its top, no link chosen. */
    void        textChanged();

    /* The lines laid out at the width shown. */
    int  lineCount() const { return (int)_lines.count; }
    void lineText(int line, UIString *out) const;
    /* The first line shown below the pinned ones (maybe in part). */
    int  topLine() const;
    /* Lines shown whole at once below the pinned ones. */
    int  visibleLines() const;
    /* The pinned lines (UIRichText::pinTop), the first ones. */
    int  pinnedLines() const { return _pinnedLines; }

    /* The links, in the order of the text: their numbers, and the line each starts on. */
    int  linkCount() const { return (int)_links.count; }
    int  linkTarget(int link) const;
    int  linkLine(int link) const;
    /* The link chosen (-1: none); choosing one brings it into view. */
    int  chosenLink() const { return _chosen; }
    void chooseLink(int link);
    /* The number of the link last followed (-1: none). */
    int  followed() const { return _followed; }
    /* Follows link `link` (UI_NOTIFY_ACTIVATED). */
    void follow(int link);
    /* The link at a local point, or -1. */
    int  linkAt(int x, int y) const;

    UIScroller  &scroller() { return _scroll; }
    UIScrollBar *scrollBar() const { return _bar; }
    /* Across: in units from the left; its bar shown while a line of code does not fit. */
    UIScroller  &acrossScroller() { return _across; }
    UIScrollBar *acrossBar() const { return _hbar; }

    virtual void   paint(UIPaintContext &ctx);
    virtual void   layout();
    virtual UISize preferredSize() const;
    virtual UISize minimumSize() const;
    virtual bool   expanding(UIOrientation o) const;
    virtual bool   onKey(const UIKeyEvent &e);
    virtual bool   onMouse(const UIMouseEvent &e);
    virtual bool   onNotify(const UINotification &n);
    virtual void   convertUnits(const UIStyleChange &change);
    virtual PlatCursor cursorAt(int x, int y) const;

private:
    struct Line {
        size_t first;   /* in _chars, _roles, _linkOf */
        int    len;
        bool   code;    /* on HELP_CODE_BG */
    };
    struct Link {
        int target;
        int line;   /* where it starts */
    };

    UIRichText   _text;
    CoreArray    _chars;    /* uint32_t: every line's characters, one after another */
    CoreArray    _roles;    /* UIRole, one per character */
    CoreArray    _linkOf;   /* int, one per character: its link, -1 */
    CoreArray    _lines;    /* Line */
    CoreArray    _links;    /* Link */
    int          _columns;  /* the width laid out at */
    int          _widest;   /* the widest line, in characters */
    int          _pinnedLines;
    int          _chosen;
    int          _followed;
    UIScrollBar *_bar;
    UIScrollBar *_hbar;
    UIScroller   _scroll;   /* units from the first line's top */
    UIScroller   _across;   /* units from the left */

    int    lineHeight() const;
    int    charWidth() const;
    UIRect textRect() const;
    /* The scrolled part of textRect(): below the pinned lines. */
    UIRect bodyRect() const;
    int    columnsShown() const;
    void   relayout();
    void   layBlock(int block, int width, CoreArray *cps, CoreArray *roles, CoreArray *links);
    void   addLine(int indent, const uint32_t *cps, const UIRole *roles, const int *links,
                   int count, bool code);
    void   syncBar();
    void   paintLine(UIPaintContext &ctx, int i, const UIRect &r);
    void   reveal(int line);
    virtual void scrollerMoved(UIScroller &scroller);

    UIRichTextView(const UIRichTextView &);
    UIRichTextView &operator=(const UIRichTextView &);
};

#endif /* UI_WIDGETS_RICH_TEXT_VIEW_H */
