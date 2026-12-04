/*
 * ide/help/IDEHelpPanel.h - The Help panel (D-090): a place of the help (IDEHelpPage) at a
 * time, as Borland C++'s help window: Tab and Shift+Tab choose a link, Enter or a click follows
 * it; Backspace (as a browser's) and its Back link go back, Forward forward. The places it
 * showed are kept (the last MAX_HISTORY), as a browser keeps them.
 *
 * Shown with no place yet (by the saved layout or its View command), it shows Contents.
 *
 * Its links do what IDEHelpPage says: go to a place, back and forward, the Index (its owner's,
 * IDEHelpPanelOwner), Copy (an example to the clipboard).
 *
 * Ownership: the dock area owns the panel; the panel owns its view, not the library or the
 * owner. Thread-safety: UI thread only.
 */
#ifndef IDE_HELP_HELP_PANEL_H
#define IDE_HELP_HELP_PANEL_H

#include "ide/help/IDEHelpPage.h"
#include "ui/dock/UIDockPanel.h"
#include "ui/widgets/UIRichTextView.h"

class IDEHelpPanelOwner {
public:
    virtual ~IDEHelpPanelOwner();
    /* The books, read now if they were not. */
    virtual const IDEHelpLibrary &library() = 0;
    /* The Index link. */
    virtual void openIndex() = 0;
};

class IDEHelpPanel : public UIDockPanel {
public:
    enum { MAX_HISTORY = 100 };

    explicit IDEHelpPanel(IDEHelpPanelOwner *owner);
    virtual ~IDEHelpPanel();

    UIRichTextView *view() const { return _view; }
    /* Shows `place`, after the one shown (those ahead of it are forgotten). */
    void            show(const IDEHelpPlace &place);
    /* The place shown; whether there is one. */
    bool            shown(IDEHelpPlace *out) const;
    bool            canGoBack() const { return _at > 0; }
    bool            canGoForward() const { return _at + 1 < (int)_history.count; }
    void            back();
    void            forward();
    /* The page shown (its links' targets). */
    const IDEHelpPage &page() const { return _page; }

    virtual void paint(UIPaintContext &ctx);
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onNotify(const UINotification &n);

private:
    IDEHelpPanelOwner    *_owner;
    UIRichTextView       *_view;
    IDEHelpPage           _page;
    CoreArray             _history;   /* IDEHelpPlace */
    int                   _at;        /* the one shown; -1: none */

    void showAt(int at);
};

#endif /* IDE_HELP_HELP_PANEL_H */
