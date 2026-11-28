#include "ui/widgets/UISections.h"

UISections::UISections() : _splitter(new UISplitter(UI_HORIZONTAL))
{
    _splitter->setStretchPane(-1);
    _splitter->setBarFocusable(false);
    _splitter->setLinedBars(true);
    addChild(_splitter);
}

UIWidget *UISections::addSection(const char *title, UIWidget *content, int share)
{
    CORE_VERIFY(sectionCount() < UISectionHeaderView::MAX_SECTIONS);
    _titles.add(title);
    _splitter->addPane(content, share);
    return content;
}

UIRect UISections::headerRect() const
{
    const UILook *l = look();
    return UIRect(0, 0, rect().w, CORE_MIN(l ? l->lineHeight() : 1, rect().h));
}

void UISections::layout()
{
    UIRect head = headerRect();
    _splitter->setRect(UIRect(0, head.h, rect().w, CORE_MAX(rect().h - head.h, 0)));
}

void UISections::paint(UIPaintContext &ctx)
{
    UISectionHeaderView v;
    v.count = 0;
    v.barWidth = 0;
    v.enabled = effectivelyEnabled();
    for (int i = 0; i < sectionCount(); i++) {
        const UIWidget *bar = i > 0 ? _splitter->bar(i) : NULL;
        if (!_splitter->paneShown(i)) {
            continue;
        }
        v.titles[v.count] = _titles.at(i).cStr();
        v.titleLens[v.count] = _titles.at(i).length();
        v.starts[v.count] = _splitter->pane(i)->rect().x;
        v.bars[v.count] = bar && bar->visible() ? bar->rect().x : -1;
        v.barWidth = bar && bar->visible() ? bar->rect().w : v.barWidth;
        v.count++;
    }
    ctx.look->paintSectionHeader(ctx, headerRect(), v);
}

bool UISections::onNotify(const UINotification &n)
{
    if (n.source == _splitter && n.kind == UI_NOTIFY_CHANGED) {
        invalidate();
        return true;
    }
    return UIWidget::onNotify(n);
}

bool UISections::expanding(UIOrientation o) const
{
    CORE_UNUSED(o);
    return true;
}

UISize UISections::preferredSize() const
{
    UISize s = _splitter->preferredSize();
    return UISize(s.w, s.h + headerRect().h);
}
