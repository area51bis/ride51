/*
 * ui/widgets/UIPickDialog.h - Picks one of many names by typing part of it
 * (D-047): a filter field over a list of names (UICompletionList), as
 * IntelliJ's file structure popup. Go to symbol shows the symbols of the
 * current file in it.
 *
 * The list shows the items that match the filter (UINameMatch), best
 * first, then in their order; the first one is selected. Up, Down,
 * PageUp and PageDown move in the list while typing in the field; Enter
 * or a double-click picks the one selected. OK needs one.
 *
 * Ownership: the items belong to the caller and must outlive the dialog;
 * the dialog owns its controls. Thread-safety: UI thread only.
 */
#ifndef UI_WIDGETS_PICK_DIALOG_H
#define UI_WIDGETS_PICK_DIALOG_H

#include "ui/widgets/UICompletionList.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UITextInput.h"

class UIPickDialog : public UIDialog {
public:
    enum { LIST_CHARS = 72, LIST_ROWS = 16 };

    UIPickDialog(const char *title, const UICompletions &items);
    virtual ~UIPickDialog();

    /* Puts `text` in the filter field (all of it selected, so typing replaces it) and filters
     * by it: a search that starts from a word. */
    void setFilter(const char *text);
    /* After OK: the item picked (an index into the items). */
    int picked() const { return _picked; }

    UITextInput      *field() const { return _field; }
    UICompletionList *list() const { return _list; }

    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onNotify(const UINotification &n);

protected:
    virtual bool canEnd(UICommandId result);

private:
    const UICompletions &_items;
    UITextInput         *_field;
    UICompletionList    *_list;
    CoreArray            _order;   /* int: the items shown */
    int                  _picked;

    void filter();
};

#endif /* UI_WIDGETS_PICK_DIALOG_H */
