/*
 * ui/widgets/UICompletionPopup.h - The completion popup of the code editor
 * (04 §2, D-047), as IntelliJ's: the names that may complete the word at
 * the cursor, from the editor's language service (UICodeAssist), under
 * the word (above it when there is no room).
 *
 * The editor keeps the focus and its keys: typing and deleting change the
 * word, and the popup filters the candidates by it (UINameMatch: best
 * first, then by rank), and closes when nothing matches, the cursor
 * leaves the word, or the word it opened on is deleted. While it shows,
 * the editor gives it Up and Down (wrapping), PageUp and PageDown, Enter
 * (replaces the word up to the cursor), Tab (replaces the whole word) and
 * Esc (closes). A click on a row chooses it, a double-click accepts it.
 * Shortcuts keep working.
 *
 * Opened by typing (`automatic`) it does not show a single candidate that
 * is already the word typed; asked for (Ctrl+Space), a single candidate
 * is inserted at once.
 *
 * Ownership: a child of the root while open; close() deletes it later,
 * and the editor that opened it forgets it then. Thread-safety: UI thread
 * only.
 */
#ifndef UI_WIDGETS_COMPLETION_POPUP_H
#define UI_WIDGETS_COMPLETION_POPUP_H

#include "ui/text/UICodeAssist.h"
#include "ui/widgets/UICompletionList.h"

class UICodeEditor;

class UICompletionPopup : public UIWidget {
public:
    enum { MAX_ROWS = 10, MAX_CHARS = 72 };

    /* Asks `assist` for the candidates at the cursor of `editor` and shows
     * them; NULL when there is nothing to show (see above). */
    static UICompletionPopup *open(UICodeEditor *editor, UICodeAssist *assist, bool automatic);

    /* Closes it (deleted later). */
    void close();
    /* The keys it takes from the editor while it shows (see above). */
    bool editorKey(const UIKeyEvent &e);
    /* After the editor's text or cursor changed: filters again, or closes. */
    void wordChanged();
    /* Inserts the selected candidate (`wholeWord`: in place of the whole
     * word, else up to the cursor) and closes. */
    void accept(bool wholeWord);

    UICompletionList    *list() const { return _list; }
    const UICompletions &items() const { return _items; }
    /* The candidate shown first, or NULL. */
    const UICompletion  *selectedItem() const;

    virtual void paint(UIPaintContext &ctx);
    virtual bool onNotify(const UINotification &n);
    virtual bool onMouse(const UIMouseEvent &e);

private:
    UICodeEditor     *_editor;
    UICompletionList *_list;
    UICompletions     _items;
    CoreArray         _order;   /* int: the items shown, best first */
    int               _line;
    int               _shortest;   /* the word may not get shorter than this */
    bool              _automatic;
    bool              _closed;

    explicit UICompletionPopup(UICodeEditor *editor);
    virtual ~UICompletionPopup();

    /* The word from the start of the candidates to the cursor; false when
     * the cursor is no longer in it. */
    bool typed(CoreStr *word) const;
    /* Filters by the word; false when nothing worth showing is left. */
    bool filter();
    void place();
};

#endif /* UI_WIDGETS_COMPLETION_POPUP_H */
