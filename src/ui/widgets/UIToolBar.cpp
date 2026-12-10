#include "ui/widgets/UIToolBar.h"

#include "core/str.h"
#include "ui/widgets/UIPopupMenu.h"

UIToolBar::UIToolBar(UICommandTable *commands) : UICommandStrip(commands)
{
}

void UIToolBar::addCommand(UICommandId id, const char *text)
{
    addItem(id, text ? text : commands()->label(id).text().cStr(), false);
}

void UIToolBar::addAlternative(UICommandId id, const UICommandChooser *chooser, const char *text)
{
    UICommandStrip::addAlternative(id, text ? text : commands()->label(id).text().cStr(),
                                   chooser);
}

void UIToolBar::addSeparator()
{
    addItem(UICommandId(), NULL, true);
}

UIToolItemView UIToolBar::view(int i) const
{
    UIToolItemView v;
    v.text = itemText(i).cStr();
    v.len = itemText(i).length();
    v.separator = isSeparator(i);
    v.widget = itemWidget(i) != NULL ? itemWidget(i)->preferredSize().w : 0;
    v.icon = v.separator || v.widget ? UI_ICON_NONE : commands()->icon(itemCommand(i));
    v.enabled = v.separator || v.widget || commands()->enabled(itemCommand(i));
    return v;
}

/* Each widget shown in its item's room, centered; those past the shown items hidden. */
void UIToolBar::layout()
{
    const UILook *l = look();
    int           shown = shownCount();
    for (int i = 0; l != NULL && i < itemCount(); i++) {
        UIWidget *w = itemWidget(i);
        if (w == NULL) {
            continue;
        }
        UISize want = w->preferredSize();
        w->setVisible(i < shown);
        w->setRect(UIRect(itemX(i) + (itemWidth(*l, i) - want.w) / 2, (rect().h - want.h) / 2,
                          want.w, want.h));
    }
}

int UIToolBar::itemWidth(const UILook &look, int i) const
{
    return look.toolItemWidth(view(i));
}

int UIToolBar::moreX() const
{
    const UILook *l = look();
    return l ? rect().w - l->toolBarMoreWidth() : rect().w;
}

/* Every item when they all fit; otherwise those that fit before the mark. */
int UIToolBar::shownCount() const
{
    const UILook *l = look();
    int i, x, n = itemCount();
    if (!l) {
        return n;
    }
    x = firstItemX(*l);
    for (i = 0; i < n; i++) {
        x += itemWidth(*l, i);
    }
    if (x <= rect().w) {
        return n;
    }
    x = firstItemX(*l);
    for (i = 0; i < n; i++) {
        x += itemWidth(*l, i);
        if (x > moreX()) {
            return i;
        }
    }
    return n;
}

void UIToolBar::paint(UIPaintContext &ctx)
{
    int i, shown = shownCount();
    UIToolItemView *items = new UIToolItemView[shown > 0 ? shown : 1];
    painting();
    for (i = 0; i < shown; i++) {
        items[i] = view(i);
    }
    ctx.look->paintToolBar(ctx, localRect(), items, shown, pressedItem(), shown < itemCount());
    delete[] items;
}

bool UIToolBar::openMore()
{
    UIMenu *menu = new UIMenu("");
    int i, shown = shownCount();
    for (i = shown; i < itemCount(); i++) {
        if (itemWidget(i) != NULL) {
            continue;   /* no menu item */
        }
        if (!isSeparator(i)) {
            menu->addCommand(itemCommand(i));
        } else if (menu->count() > 0 && i + 1 < itemCount()) {
            menu->addSeparator();
        }
    }
    return UIPopupMenu::show(this, menu, UIPoint(moreX(), rect().h));
}

bool UIToolBar::pressOutsideItems(const UIMouseEvent &e)
{
    if (hasMore() && e.x >= moreX()) {
        openMore();
        return true;
    }
    return false;
}

/* "Label (Shortcut)" of the item under the pointer. */
bool UIToolBar::tooltipAt(int x, int y, UIString *out, UIRect *area) const
{
    const UILook *l = look();
    int i = itemAt(x);
    UICommandId id;
    CoreStrBuf text;

    CORE_UNUSED(y);
    if (i < 0 || !l) {
        return false;
    }
    id = itemCommand(i);
    core_strbuf_init(&text);
    core_strbuf_append_cstr(&text, commands()->label(id).text().cStr());
    if (!commands()->shortcut(id).empty()) {
        core_strbuf_append_cstr(&text, " (");
        UICommandTable::shortcutLabel(commands()->shortcut(id), &text);
        core_strbuf_append_cstr(&text, ")");
    }
    out->set(core_strbuf_cstr(&text), text.len);
    core_strbuf_fini(&text);
    *area = UIRect(itemX(i), 0, itemWidth(*l, i), rect().h);
    return true;
}
