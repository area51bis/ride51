/*
 * ui/widgets/UIDropDown.h - The drop-down list of combo boxes.
 *
 * UIDropDown is a popup session (UIPopupSession) that shows a list box
 * right below its anchor, as wide as the anchor (or as its longest item,
 * within the screen) and at most MAX_ROWS rows
 * high, or above the anchor when there is no room below. It holds a copy of
 * the items, so it never refers to its owner's list.
 *   Keys: Up/Down/PageUp/PageDown/Home/End and letters move the selection;
 *   Enter, Alt+Down, Alt+Up or F4 choose it; Esc closes without a choice.
 *   Mouse: releasing the button on an item chooses it; a press outside the
 *   list closes without a choice.
 * The owner hears about it through UIDropDownClient: dropDownChosen (after
 * the list closed and the focus came back) and dropDownClosed.
 *
 * UIDropDownOwner is the part that every combo shares: its items, the open
 * drop-down and its lifetime (an owner deleted while its list is open
 * closes the list without being called back).
 */
#ifndef UI_WIDGETS_DROP_DOWN_H
#define UI_WIDGETS_DROP_DOWN_H

#include "ui/UIStringList.h"
#include "ui/widgets/UIListBox.h"
#include "ui/widgets/UIPopupSession.h"

class UIDropDownClient {
public:
    virtual ~UIDropDownClient();
    virtual void dropDownChosen(int index) = 0;
    /* The list closed (after dropDownChosen, if there was a choice). */
    virtual void dropDownClosed() = 0;
};

class UIDropDown : public UIPopupSession {
public:
    enum { MAX_ROWS = 8 };

    explicit UIDropDown(UIDropDownClient *client);

    /* Opens under (or above) `anchor`; `selected` is highlighted (-1 =
     * none). Returns false when it cannot open (no screen, no items); the
     * caller then deletes it. */
    bool show(UIWidget *anchor, const UIStringList &items, int selected);
    /* The client is going away: close without calling it. */
    void detach();
    UIListBox *list() const { return _list; }

    virtual void dismiss();
    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onNotify(const UINotification &n);
    virtual void paint(UIPaintContext &ctx);

    /* Alt+Down, Alt+Up or F4: the keys that open and close a drop-down. */
    static bool isToggleKey(const UIKeyEvent &e);
    /* Where a combo's arrow goes: the right end of `local`. */
    static UIRect arrowRect(const UILook &look, const UIRect &local);
    /* The size of a combo's field that shows `chars` characters, its arrow included. */
    static UISize fieldSize(const UILook &look, int chars);

private:
    UIDropDownClient *_client;
    UIListBox        *_list;

    void accept();
};

class UIDropDownOwner : public UIDropDownClient {
public:
    UIDropDownOwner();
    virtual ~UIDropDownOwner();

    int  addItem(const char *utf8);   /* returns its index */
    void clearItems();
    const UIStringList &items() const { return _items; }

    bool dropDownOpen() const { return _dropDown != NULL; }
    /* The open list (tests and scripted input), or NULL. */
    UIDropDown *dropDown() const { return _dropDown; }

    virtual void dropDownClosed();

protected:
    /* Opens the list under `anchor` with `selected` highlighted. */
    void openDropDown(UIWidget *anchor, int selected);
    void closeDropDown();
    /* The items or the open state changed (repaint, fix the selection). */
    virtual void dropDownStateChanged() = 0;

private:
    UIStringList _items;
    UIDropDown  *_dropDown;
};

#endif /* UI_WIDGETS_DROP_DOWN_H */
