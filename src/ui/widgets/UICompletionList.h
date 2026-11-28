/*
 * ui/widgets/UICompletionList.h - A list of names (D-047): the rows of a
 * completion popup or of a list of symbols, each a badge and the name in
 * the colour of its kind, a dimmed tail and a detail at the right
 * (UILook::paintCompletionRow).
 *
 * It shows some of the items of a UICompletions in a given order (the
 * indexes of those that match what was typed, best first). Keys and mouse
 * as every UIListControl, but for type-ahead (the letters are the
 * filter's): Enter and double-click send UI_NOTIFY_ACTIVATED.
 *
 * Ownership: the items and the order belong to the caller and must
 * outlive their use here (setItems again after they change).
 */
#ifndef UI_WIDGETS_COMPLETION_LIST_H
#define UI_WIDGETS_COMPLETION_LIST_H

#include "ui/text/UICompletions.h"
#include "ui/widgets/UIListControl.h"

class UICompletionList : public UIListControl {
public:
    UICompletionList();

    /* Rows: the items `order` (int) names, in its order; `selected` row
     * (-1: none). */
    void setItems(const UICompletions *items, const CoreArray *order, int selected);
    /* The item a row shows (an index into the items), or -1. */
    int  itemOf(int row) const;
    /* Characters of the widest name with its tail, and of the widest
     * detail, among the first `rows` rows (all: -1). */
    void widest(int rows, int *text, int *detail) const;
    /* Whether the rows show as the ones in use (selection lit) without
     * the focus: a popup whose keys come from the editor. */
    void setActive(bool active) { _active = active; }

    virtual int  rowCount() const;
    virtual bool onText(uint32_t codepoint, uint32_t modifiers);

protected:
    virtual void            paintRow(UIPaintContext &ctx, const UIRect &r, int row);
    virtual const UIString &rowText(int row) const;

private:
    const UICompletions *_items;
    const CoreArray     *_order;
    bool                 _active;
};

#endif /* UI_WIDGETS_COMPLETION_LIST_H */
