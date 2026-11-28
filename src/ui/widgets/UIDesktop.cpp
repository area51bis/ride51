#include "ui/widgets/UIDesktop.h"

#include "ui/UILook.h"
#include "ui/widgets/UIWindow.h"

UIDesktop::UIDesktop()
{
}

void UIDesktop::paint(UIPaintContext &ctx)
{
    ctx.look->paintDesktop(ctx, localRect());
}

void UIDesktop::layout()
{
    UIWidget *c;
    for (c = firstChild(); c; c = c->nextSibling()) {
        static_cast<UIWindow *>(c)->fitToParent();   /* the desktop holds only windows */
    }
}

void UIDesktop::addWindow(UIWindow *window)
{
    addChild(window);
    layout();
    window->setFocus();
}

UIWindow *UIDesktop::topWindow() const
{
    UIWidget *c;
    for (c = lastChild(); c; c = c->prevSibling()) {
        if (c->visible()) {
            return static_cast<UIWindow *>(c);
        }
    }
    return NULL;
}

int UIDesktop::windowCount() const
{
    UIWidget *c;
    int n = 0;
    for (c = firstChild(); c; c = c->nextSibling()) {
        n += c->visible() ? 1 : 0;
    }
    return n;
}

void UIDesktop::selectNext()
{
    UIWidget *c;
    for (c = firstChild(); c && !c->visible(); c = c->nextSibling()) {
    }
    if (c && c != topWindow()) {
        raiseChild(c);
        c->setFocus();
    }
}

void UIDesktop::selectPrevious()
{
    UIWindow *top = topWindow();
    if (top && windowCount() > 1) {
        lowerChild(top);
        topWindow()->setFocus();
    }
}

int UIDesktop::arrangeable(UIWindow ***out) const
{
    UIWidget *c;
    int n = 0;
    *out = new UIWindow *[windowCount() > 0 ? windowCount() : 1];
    for (c = firstChild(); c; c = c->nextSibling()) {
        UIWindow *w = static_cast<UIWindow *>(c);
        if (w->visible() && w->resizable()) {
            if (w->zoomed()) {
                w->zoom();   /* restore before arranging */
            }
            (*out)[n++] = w;
        }
    }
    return n;
}

void UIDesktop::cascade()
{
    const UILook *l = look();
    UIWindow **wins;
    int n = arrangeable(&wins), i, last;
    UISize minSize = l ? l->minWindowSize() : UISize(1, 1);
    int dx = l ? l->charWidth() : 1, dy = l ? l->lineHeight() : 1;

    /* Each window one character and one line further; the offset stops
     * growing where a window would get smaller than its minimum. */
    last = CORE_MAX(CORE_MIN(n - 1, CORE_MIN((rect().w - minSize.w) / dx,
                                             (rect().h - minSize.h) / dy)), 0);
    for (i = 0; i < n; i++) {
        int k = CORE_MIN(i, last);
        wins[i]->setFrameRect(UIRect(k * dx, k * dy, rect().w - last * dx, rect().h - last * dy));
    }
    delete[] wins;
}

void UIDesktop::tile()
{
    UIWindow **wins;
    int n = arrangeable(&wins), cols, col, k = 0;

    for (cols = 1; cols * cols < n; cols++) {
    }
    for (col = 0; col < cols && k < n; col++) {
        /* The last n % cols columns take one window more. */
        int rows = n / cols + (col >= cols - n % cols && n % cols ? 1 : 0), row;
        int x0 = rect().w * col / cols, x1 = rect().w * (col + 1) / cols;
        for (row = 0; row < rows && k < n; row++, k++) {
            int y0 = rect().h * row / rows, y1 = rect().h * (row + 1) / rows;
            wins[n - 1 - k]->setFrameRect(UIRect(x0, y0, x1 - x0, y1 - y0));   /* top first */
        }
    }
    delete[] wins;
}
