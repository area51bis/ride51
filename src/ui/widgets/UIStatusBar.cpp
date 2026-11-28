#include "ui/widgets/UIStatusBar.h"

#include "core/str.h"

UIStatusBar::UIStatusBar(UICommandTable *commands) : UICommandStrip(commands)
{
}

UIStatusItemView UIStatusBar::view(int i, UIString *key) const
{
    UICommandId id = itemCommand(i);
    UIStatusItemView v;
    CoreStrBuf text;

    core_strbuf_init(&text);
    UICommandTable::formatShortcut(commands()->shortcut(id), &text);
    key->set(core_strbuf_cstr(&text), text.len);
    core_strbuf_fini(&text);
    v.key = key->cStr();
    v.label = &commands()->label(id);
    v.enabled = commands()->enabled(id);
    return v;
}

int UIStatusBar::itemWidth(const UILook &look, int i) const
{
    UIString key;
    return look.statusItemWidth(view(i, &key));
}

void UIStatusBar::paint(UIPaintContext &ctx)
{
    int i, n = itemCount();
    UIStatusItemView *items = new UIStatusItemView[n > 0 ? n : 1];
    UIString *keys = new UIString[n > 0 ? n : 1];
    painting();
    for (i = 0; i < n; i++) {
        items[i] = view(i, &keys[i]);
    }
    ctx.look->paintStatusBar(ctx, localRect(), items, n, pressedItem());
    delete[] items;
    delete[] keys;
}
