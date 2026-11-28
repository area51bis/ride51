/*
 * ui/widgets/UIListBox.h - List of text items with one selection and a
 * vertical scroll bar (spec §4.3).
 *
 * Keys and mouse as every UIListControl: Up/Down, PageUp/PageDown,
 * Home/End, type-ahead by first letter, Enter and double-click send
 * UI_NOTIFY_ACTIVATED, the wheel scrolls. Every selection change made by
 * the user sends UI_NOTIFY_CHANGED.
 *
 * Limits: single selection; items are plain text, one line each, each
 * with an icon if given.
 * Ownership: the list owns its item texts and its scroll bar.
 */
#ifndef UI_WIDGETS_LIST_BOX_H
#define UI_WIDGETS_LIST_BOX_H

#include "ui/UIIcon.h"
#include "ui/UIStringList.h"
#include "ui/widgets/UIListControl.h"

class UIListBox : public UIListControl {
public:
    UIListBox();
    virtual ~UIListBox();

    /* Returns its index; `icon` before its text (UIListRowView). */
    int  addItem(const char *utf8, UIIcon icon = UI_ICON_NONE);
    void clear();
    /* Replaces the items with a copy of `items`; nothing is selected. */
    void setItems(const UIStringList &items);
    int  count() const { return _items.count(); }
    const UIString &item(int index) const { return _items.at(index); }
    UIIcon          icon(int index) const;

    virtual int rowCount() const { return _items.count(); }

protected:
    virtual void paintRow(UIPaintContext &ctx, const UIRect &r, int row);
    virtual const UIString &rowText(int row) const { return _items.at(row); }

private:
    UIStringList _items;
    CoreArray    _icons;   /* UIIcon per item */
};

#endif /* UI_WIDGETS_LIST_BOX_H */
