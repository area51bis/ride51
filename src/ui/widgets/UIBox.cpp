#include "ui/widgets/UIBox.h"

UIBox::UIBox(UIOrientation o, UISpacing gap) : UIGrid(gap), _orientation(o), _count(0)
{
}

UIWidget *UIBox::add(UIWidget *w, int stretch, UIAlign align)
{
    int at = _count++;
    if (_orientation == UI_HORIZONTAL) {
        UIGrid::add(w, 0, at, 1, 1, UI_ALIGN_AUTO, align);
        setColumnStretch(at, stretch);
    } else {
        UIGrid::add(w, at, 0, 1, 1, align, UI_ALIGN_AUTO);
        setRowStretch(at, stretch);
    }
    return w;
}

void UIBox::addStretch(int stretch)
{
    int at = _count++;
    if (_orientation == UI_HORIZONTAL) {
        setColumnStretch(at, stretch);
    } else {
        setRowStretch(at, stretch);
    }
}
