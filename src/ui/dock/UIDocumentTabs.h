/*
 * ui/dock/UIDocumentTabs.h - The documents of the document area as tabs
 * (D-035), as IntelliJ shows its editors: a row of tabs, one per document,
 * each with its title (a '*' before it while modified) and a close button;
 * the current document fills the rest. It is the content of the dock
 * area's document node (UIDockDocuments).
 *
 * A document is any widget (the IDE puts a code editor in each); the tabs
 * know no files. Closing asks the owner first (UIDocumentTabsOwner), which
 * may ask to save and refuse; the tabs then delete the document.
 *
 * Mouse: click a tab to show its document and focus it; drag it along the
 * row to reorder the tabs (the tab follows the pointer, a mark shows where
 * it goes; Esc cancels); its close button
 * or the middle button closes it; the tooltip of a tab is the document's
 * (its full path, say). Commands (standard, routed to the focus as the
 * edit commands are, UIFocusCommands): ui.document.close (Ctrl+F4),
 * ui.document.next and ui.document.previous (Alt+Right, Alt+Left; they
 * wrap around). The strip shows active while the focus is inside.
 *
 * Tabs that do not fit are hidden at the ends (◄ ► marks); the strip
 * keeps the current tab shown. With no document there is no row of tabs:
 * the area shows the panels' background (UILook::paintNoDocuments).
 *
 * Limits: tabs are not dragged out of the row, and there is no list of all
 * the documents yet; one row of tabs; overlapping windows
 * (the other option of D-035) are not offered by this widget.
 * Ownership: owns its documents and their titles; not the owner.
 * Thread-safety: UI thread only.
 */
#ifndef UI_DOCK_DOCUMENT_TABS_H
#define UI_DOCK_DOCUMENT_TABS_H

#include "core/array.h"
#include "ui/UIString.h"
#include "ui/UITabStrip.h"
#include "ui/UIWidget.h"

class UIDocumentTabs;

class UIDocumentTabsOwner {
public:
    virtual ~UIDocumentTabsOwner();
    /* Whether `page` may close now (the owner may ask to save it first). */
    virtual bool documentCanClose(UIDocumentTabs *tabs, UIWidget *page) = 0;
    /* Another document became the current one (or none: NULL). */
    virtual void documentShown(UIDocumentTabs *tabs, UIWidget *page);
    /* Something inside `page` sent UI_NOTIFY_CHANGED (its text changed). */
    virtual void documentChanged(UIDocumentTabs *tabs, UIWidget *page);
};

class UIDocumentTabs : public UIWidget {
public:
    UIDocumentTabs();
    virtual ~UIDocumentTabs();

    void setOwner(UIDocumentTabsOwner *owner) { _owner = owner; }

    /* Adds `page` (owned) after the current tab and shows it. */
    /* Adds a document after the current one and shows it, the focus moved into it unless
     * `focus` is false. */
    int       addDocument(UIWidget *page, const char *title, bool focus = true);
    int       count() const { return (int)_docs.count; }
    UIWidget *page(int index) const;
    int       indexOf(const UIWidget *page) const;
    /* The tab of a widget inside a document (its page or a descendant). */
    int       indexContaining(const UIWidget *widget) const;

    void            setTitle(int index, const char *title);
    const UIString &title(int index) const;
    void            setModified(int index, bool modified);
    bool            modified(int index) const;
    void            setDocumentTooltip(int index, const char *text);

    int       current() const { return _current; }
    UIWidget *currentPage() const { return _current >= 0 ? page(_current) : NULL; }
    /* Shows document `index` and moves the focus into it (unless `focus` is false: a
     * debugger showing where it stopped while the user steps in another panel). */
    void      setCurrent(int index, bool focus = true);
    /* Closes document `index` if the owner agrees; true if it closed. */
    bool      close(int index);
    /* Closes it without asking. */
    void      remove(int index);
    /* Puts document `from` at `to` (the current one stays current). */
    void      moveDocument(int from, int to);

    /* Tab at a local point, or -1; `onClose` tells whether on its button. */
    int    tabAt(int x, int y, bool *onClose) const;
    /* The hidden tab whose mark of hidden tabs is at a point of the row
     * (UITabStrip::hiddenAt), or -1. */
    int    hiddenTabAt(int x, int y) const;
    UIRect pageRect() const;
    int    firstShown() const { return _strip.first(); }

    virtual void paint(UIPaintContext &ctx);
    virtual void layout();
    virtual bool expanding(UIOrientation o) const;
    virtual bool onMouse(const UIMouseEvent &e);
    virtual bool onKey(const UIKeyEvent &e);
    virtual void onFocusWithinChanged(bool inside);
    virtual bool tooltipAt(int x, int y, UIString *out, UIRect *area) const;
    /* UI_NOTIFY_CHANGED from inside a document goes to the owner. */
    virtual bool onNotify(const UINotification &n);
    virtual bool focusCommandState(UICommandId id, bool *enabled) const;
    virtual void runFocusCommand(UICommandId id);

private:
    struct Doc {
        UIWidget *page;
        UIString *label;     /* the title as shown ("*" while modified) */
        UIString *title;
        UIString *tooltip;
        bool      modified;
    };

    CoreArray            _docs;      /* Doc */
    int                  _current;
    UITabStrip           _strip;
    UIDocumentTabsOwner *_owner;
    bool                 _active;
    int                  _pressedClose;   /* tab whose close button is held, -1 */
    int                  _pressedTab;     /* tab held to be dragged, -1 */
    bool                 _dragging;       /* along the row */
    UIPoint              _pressPoint;
    int                  _dragX;          /* the pointer, local */
    int                  _grab;           /* where in its tab it was taken */

    Doc &doc(int index) const { return *CORE_ARRAY_AT(&_docs, Doc, (size_t)index); }
    void updateLabel(int index);
    /* Tab widths (delete[]) and the room for them; NULL without a look. */
    int *tabWidths(int *room) const;
    void keepCurrentShown();
    void cycle(int dir);
    /* The local x of shown tab `index` in the row, or -1. */
    int  tabX(int index) const;
    /* Where a tab dropped at local `x` goes (before that tab; count(): last) and the local x
     * of the gap. */
    int  insertionAt(int x, int *gapX) const;
    void endDrag(bool drop);
};

#endif /* UI_DOCK_DOCUMENT_TABS_H */
