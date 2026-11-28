#include "ui/widgets/UIRadioGroup.h"

#include "ui/UILook.h"

UIRadioGroup::UIRadioGroup() : _count(0), _selected(-1)
{
}

int UIRadioGroup::addOption(const char *label)
{
    UIRadioButton *b = new UIRadioButton(this, label, _count);
    addChild(b);
    _count++;
    updateTabStop();
    layout();
    return _count - 1;
}

UIRadioButton *UIRadioGroup::option(int index) const
{
    UIWidget *c = firstChild();
    int i;
    for (i = 0; c && i < index; i++) {
        c = c->nextSibling();
    }
    return index >= 0 ? static_cast<UIRadioButton *>(c) : NULL;   /* children are options */
}

void UIRadioGroup::updateTabStop()
{
    UIWidget *c;
    int stop = _selected >= 0 ? _selected : 0;
    for (c = firstChild(); c; c = c->nextSibling()) {
        UIRadioButton *b = static_cast<UIRadioButton *>(c);
        b->setFocusable(b->index() == stop);
    }
}

void UIRadioGroup::setSelected(int index)
{
    UIWidget *c;
    if (index < -1 || index >= _count || index == _selected) {
        return;
    }
    _selected = index;
    /* The option keeping the focus must stay focusable while it moves. */
    for (c = firstChild(); c; c = c->nextSibling()) {
        c->invalidate();
    }
    updateTabStop();
}

void UIRadioGroup::choose(int index)
{
    bool changed = index != _selected;
    UIRadioButton *b = option(index);
    if (!b) {
        return;
    }
    setSelected(index);
    b->setFocus();
    if (changed) {
        notify(UI_NOTIFY_CHANGED);
    }
}

/* One line per option, kept apart like the rows of any group of controls
 * (the look's related spacing), so options and check boxes line up. */
int UIRadioGroup::gap() const
{
    const UILook *l = look();
    return l ? l->spacing(UI_SPACING_RELATED).h : 0;
}

void UIRadioGroup::layout()
{
    const UILook *l = look();
    UIWidget *c;
    int y = 0, h = l ? l->lineHeight() : 1;
    for (c = firstChild(); c; c = c->nextSibling()) {
        c->setRect(UIRect(0, y, rect().w, h));
        y += h + gap();
    }
}

UISize UIRadioGroup::preferredSize() const
{
    UIWidget *c;
    UISize s;
    for (c = firstChild(); c; c = c->nextSibling()) {
        UISize p = c->preferredSize();
        s.w = CORE_MAX(s.w, p.w);
        s.h += p.h + (c != firstChild() ? gap() : 0);
    }
    return s;
}
