#include "ui/widgets/UIDropDown.h"

#include "ui/UILook.h"

UIDropDownClient::~UIDropDownClient()
{
}

/* ---- The list: releasing the button on an item chooses it ------------- */

class UIDropDownList : public UIListBox {
public:
    virtual bool onMouse(const UIMouseEvent &e)
    {
        bool handled = UIListBox::onMouse(e);
        if (e.kind == UI_MOUSE_UP && handled) {
            int i = itemAt(e.x, e.y);
            if (i >= 0 && i == selected()) {
                notify(UI_NOTIFY_ACTIVATED);
            }
        }
        return handled;
    }
};

/* ---- Session ----------------------------------------------------------- */

UIDropDown::UIDropDown(UIDropDownClient *client)
    : _client(client), _list(new UIDropDownList())
{
    _list->setFramed(true);
    addChild(_list);
}

bool UIDropDown::show(UIWidget *anchor, const UIStringList &items, int selected)
{
    const UILook *l = anchor->look();
    UIPoint at = anchor->screenOrigin();
    UISize shadow;
    UIRect probe(0, 0, 100, 100);
    int rows, h, w, below, chars = 0;

    if (!l || items.count() == 0 || !open(anchor, _list)) {
        return false;
    }
    _list->setItems(items);
    rows = CORE_MIN(items.count(), (int)MAX_ROWS);
    h = rows * l->lineHeight() + probe.h - l->listClientRect(probe).h;   /* + the frame */
    for (int i = 0; i < items.count(); i++) {
        chars = CORE_MAX(chars, (int)items.at(i).charCount());
    }
    /* as wide as the anchor, or as its longest item (a combo narrower than its items) */
    w = CORE_MAX(anchor->rect().w, (chars + 2) * l->charWidth() + l->scrollBarThickness() +
                                       probe.w - l->listClientRect(probe).w);
    shadow = l->shadowSize();
    w = CORE_MIN(w, CORE_MAX(rect().w - shadow.w, 0));
    below = at.y + anchor->rect().h;
    /* Below the anchor when it fits with its shadow, else above it. */
    at.y = below + h + shadow.h <= rect().h ? below : CORE_MAX(at.y - h, 0);
    at.x = CORE_MAX(CORE_MIN(at.x, rect().w - w - shadow.w), 0);
    _list->setRect(UIRect(at.x, at.y, w, h));
    _list->setSelected(selected);
    return true;
}

void UIDropDown::detach()
{
    _client = NULL;
    dismiss();
}

void UIDropDown::dismiss()
{
    UIDropDownClient *client = _client;
    if (!isOpen()) {
        return;
    }
    _client = NULL;
    UIPopupSession::dismiss();
    if (client) {
        client->dropDownClosed();
    }
}

/* Closes first, so the focus is back on the owner when it hears the choice. */
void UIDropDown::accept()
{
    UIDropDownClient *client = _client;
    int index = _list->selected();

    if (!isOpen()) {
        return;
    }
    _client = NULL;
    UIPopupSession::dismiss();
    if (client) {
        if (index >= 0) {
            client->dropDownChosen(index);
        }
        client->dropDownClosed();
    }
}

bool UIDropDown::isToggleKey(const UIKeyEvent &e)
{
    const uint32_t others = PLAT_MOD_CTRL | PLAT_MOD_SHIFT | PLAT_MOD_SUPER;
    if (e.modifiers & others) {
        return false;
    }
    if (e.modifiers & PLAT_MOD_ALT) {
        return e.scancode == PLAT_SCANCODE_DOWN || e.scancode == PLAT_SCANCODE_UP;
    }
    return e.scancode == PLAT_SCANCODE_F4;
}

UIRect UIDropDown::arrowRect(const UILook &look, const UIRect &local)
{
    int w = look.comboArrowWidth();
    return UIRect(local.right() - w, local.y, w, local.h);
}

UISize UIDropDown::fieldSize(const UILook &look, int chars)
{
    const UIRect probe(0, 0, 1000, 1);
    int          padding = probe.w - look.textInputTextRect(probe).w;   /* the field's margins */
    return UISize(padding + chars * look.charWidth() + look.comboArrowWidth(), look.fieldHeight());
}

bool UIDropDown::onKey(const UIKeyEvent &e)
{
    if (isToggleKey(e)) {
        accept();
    } else if (e.scancode == PLAT_SCANCODE_ESCAPE) {
        dismiss();
    }
    return true;   /* nothing leaves the drop-down (UIPopupSession) */
}

bool UIDropDown::onNotify(const UINotification &n)
{
    if (n.source == _list && n.kind == UI_NOTIFY_ACTIVATED) {
        accept();
    }
    return true;   /* the list's notifications are the drop-down's own */
}

void UIDropDown::paint(UIPaintContext &ctx)
{
    ctx.look->paintShadow(ctx, _list->rect());
}

/* ---- Owner ------------------------------------------------------------- */

UIDropDownOwner::UIDropDownOwner() : _dropDown(NULL)
{
}

UIDropDownOwner::~UIDropDownOwner()
{
    if (_dropDown) {
        _dropDown->detach();
    }
}

int UIDropDownOwner::addItem(const char *utf8)
{
    int index = _items.add(utf8);
    dropDownStateChanged();
    return index;
}

void UIDropDownOwner::clearItems()
{
    closeDropDown();
    _items.clear();
    dropDownStateChanged();
}

void UIDropDownOwner::openDropDown(UIWidget *anchor, int selected)
{
    if (_dropDown) {
        return;
    }
    _dropDown = new UIDropDown(this);
    if (!_dropDown->show(anchor, _items, selected)) {
        delete _dropDown;
        _dropDown = NULL;
    }
    dropDownStateChanged();
}

void UIDropDownOwner::closeDropDown()
{
    if (_dropDown) {
        _dropDown->dismiss();   /* calls dropDownClosed */
    }
}

void UIDropDownOwner::dropDownClosed()
{
    _dropDown = NULL;
    dropDownStateChanged();
}
