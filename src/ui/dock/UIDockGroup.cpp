#include "ui/dock/UIDockGroup.h"

#include "ui/UIScreen.h"
#include "ui/dock/UIDockArea.h"

UIDockGroup::UIDockGroup(UIDockArea *area, Placement placement)
    : UIDockNode(UI_DOCK_GROUP), _area(area), _placement(placement), _current(NULL),
      _maximized(false), _active(false), _press(PRESS_NONE), _pressPanel(NULL),
      _button(UI_DOCK_PART_NONE), _buttonInside(false), _edgeSide(UI_DOCK_CENTER), _edgeAt(0)
{
    core_array_init(&_panels, sizeof(UIDockPanel *));
    setRaisesOnClick(placement == FLOATING);   /* floating ones come to the front */
}

UIDockGroup::~UIDockGroup()
{
    core_array_fini(&_panels);   /* the panels are children */
}

/* ---- Panels ------------------------------------------------------------ */

UIDockPanel *UIDockGroup::panel(int index) const
{
    return *CORE_ARRAY_AT(&_panels, UIDockPanel *, (size_t)index);
}

int UIDockGroup::indexOf(const UIDockPanel *p) const
{
    int i;
    for (i = 0; i < panelCount(); i++) {
        if (panel(i) == p) {
            return i;
        }
    }
    return -1;
}

int UIDockGroup::visibleCount() const
{
    int i, n = 0;
    for (i = 0; i < panelCount(); i++) {
        n += panel(i)->hidden() ? 0 : 1;
    }
    return n;
}

int UIDockGroup::tabIndex(const UIDockPanel *p) const
{
    int i, n = 0;
    for (i = 0; i < panelCount(); i++) {
        if (panel(i) == p) {
            return p->hidden() ? -1 : n;
        }
        n += panel(i)->hidden() ? 0 : 1;
    }
    return -1;
}

void UIDockGroup::insertPanel(int index, UIDockPanel *p)
{
    CORE_ASSERT(index >= 0 && index <= panelCount());
    core_array_insert(&_panels, (size_t)index, &p);
    p->setVisible(false);
    addChild(p);
    p->setRect(clientRect());
    if (!_current) {
        setCurrent(p);
    }
    keepCurrentShown();
    invalidate();
}

void UIDockGroup::placePanel(UIDockPanel *p, int tab)
{
    int i, at, n = 0;
    if (indexOf(p) >= 0) {
        core_array_remove(&_panels, (size_t)indexOf(p));
    } else {
        p->setVisible(false);
        addChild(p);
        p->setRect(clientRect());
    }
    /* Before the panel that has tab number `tab` (hidden ones skipped),
     * else last: counted once the panel is out of the list. */
    at = panelCount();
    for (i = 0; i < panelCount(); i++) {
        if (!panel(i)->hidden() && n++ == tab) {
            at = i;
            break;
        }
    }
    core_array_insert(&_panels, (size_t)at, &p);
    if (!_current) {
        setCurrent(p);
    }
    keepCurrentShown();
    invalidate();
}

void UIDockGroup::takePanel(UIDockPanel *p)
{
    int i = indexOf(p);
    CORE_ASSERT(i >= 0);
    core_array_remove(&_panels, (size_t)i);
    removeChild(p);
    p->setVisible(true);
    if (_current == p) {
        _current = NULL;
        refreshCurrent();
    }
    keepCurrentShown();
    invalidate();
}

void UIDockGroup::setCurrent(UIDockPanel *p)
{
    if (p == _current || indexOf(p) < 0) {
        return;
    }
    if (_current) {
        _current->setVisible(false);
    }
    _current = p;
    _current->setVisible(!_current->hidden());
    keepCurrentShown();
    invalidate();
    _area->groupChanged(this);
}

void UIDockGroup::refreshCurrent()
{
    int i;
    if (_current && _current->hidden()) {
        UIDockPanel *next = cycle(1);
        _current->setVisible(false);
        _current = next ? next : _current;
    }
    if (!_current) {
        for (i = 0; i < panelCount() && !_current; i++) {
            if (!panel(i)->hidden()) {
                _current = panel(i);
            }
        }
        if (!_current && panelCount() > 0) {
            _current = panel(0);
        }
    }
    if (_current) {
        _current->setVisible(!_current->hidden());
    }
    keepCurrentShown();
    invalidate();
    _area->groupChanged(this);
}

UIDockPanel *UIDockGroup::cycle(int dir) const
{
    int n = panelCount(), start = _current ? indexOf(_current) : 0, k;
    for (k = 1; k <= n; k++) {
        UIDockPanel *p = panel(((start + dir * k) % n + n) % n);
        if (!p->hidden() && p != _current) {
            return p;
        }
    }
    return NULL;
}

void UIDockGroup::setMaximized(bool maximized)
{
    _maximized = maximized;
    invalidate();
}

/* ---- Geometry ---------------------------------------------------------- */

UIRect UIDockGroup::stripRect() const
{
    const UILook *l = look();
    return l ? l->dockStripRect(localRect(), listed()) : UIRect();
}

bool UIDockGroup::listed() const
{
    const UILook *l = look();
    UIDockPanel **panels;
    int *widths, n = tabs(&panels, &widths), total = 0, i;
    for (i = 0; i < n; i++) {
        total += widths[i];
    }
    delete[] panels;
    delete[] widths;
    return l && n > 1 && total > l->dockStripRect(localRect(), false).w;
}

UIRect UIDockGroup::tabRect(const UIDockPanel *p) const
{
    UIRect strip = stripRect();
    UIDockPanel **panels;
    int *widths, n = tabs(&panels, &widths), last = _strip.lastShown(widths, n, strip.w);
    int x = strip.x, i;
    UIRect r;
    for (i = _strip.first(); i <= last && i < n; i++) {
        if (panels[i] == p) {
            r = UIRect(x, strip.y, CORE_MIN(widths[i], strip.right() - x), strip.h);
            break;
        }
        x += widths[i];
    }
    delete[] panels;
    delete[] widths;
    return r;
}

UIRect UIDockGroup::clientRect() const
{
    const UILook *l = look();
    return l ? l->dockClientRect(localRect(), view()) : localRect();
}

int UIDockGroup::tabs(UIDockPanel ***panels, int **widths) const
{
    const UILook *l = look();
    int i, n = 0;
    *panels = new UIDockPanel *[panelCount() > 0 ? panelCount() : 1];
    *widths = new int[panelCount() > 0 ? panelCount() : 1];
    for (i = 0; i < panelCount(); i++) {
        if (!panel(i)->hidden()) {
            (*panels)[n] = panel(i);
            (*widths)[n] = l ? l->dockTabWidth(panel(i)->title()) : 1;
            n++;
        }
    }
    return n;
}

void UIDockGroup::keepCurrentShown()
{
    UIDockPanel **panels;
    int *widths, n = tabs(&panels, &widths), current = tabIndex(_current);
    if (_strip.keepShown(widths, n, CORE_MAX(current, 0), stripRect().w)) {
        invalidate();
    }
    delete[] panels;
    delete[] widths;
}

UIDockPanel *UIDockGroup::tabAt(int x, int y) const
{
    UIRect strip = stripRect();
    UIDockPanel **panels, *found = NULL;
    int *widths, n, i;
    if (!strip.contains(x, y)) {
        return NULL;
    }
    n = tabs(&panels, &widths);
    i = _strip.tabAt(widths, n, strip.w, x - strip.x);
    found = i >= 0 ? panels[i] : NULL;
    delete[] panels;
    delete[] widths;
    return found;
}

int UIDockGroup::insertionAt(int x, int *gapX) const
{
    UIRect strip = stripRect();
    UIDockPanel **panels;
    int *widths, n = tabs(&panels, &widths), last, tx = strip.x, i;
    int at;

    last = _strip.lastShown(widths, n, strip.w);
    at = last + 1;
    for (i = _strip.first(); i <= last; i++) {
        if (x < tx + widths[i] / 2) {
            at = i;
            break;
        }
        tx += widths[i];
    }
    *gapX = CORE_MIN(tx, CORE_MAX(strip.right() - 1, strip.x));
    delete[] panels;
    delete[] widths;
    return at;
}

void UIDockGroup::layout()
{
    int i;
    for (i = 0; i < panelCount(); i++) {
        panel(i)->setRect(clientRect());
    }
    keepCurrentShown();
}

/* ---- Painting ---------------------------------------------------------- */

UIDockGroupView UIDockGroup::view() const
{
    UIDockGroupView v;
    v.titles = NULL;
    v.count = 0;
    v.current = -1;
    v.list = listed();
    v.active = _active;
    v.maximized = _maximized;
    v.floating = floating();
    v.pressed = _press == PRESS_BUTTON && _buttonInside ? _button : UI_DOCK_PART_NONE;
    v.enabled = effectivelyEnabled();
    v.openBottom = docked() && UIDockArea::framedBelow(this);
    return v;
}

UIDockPart UIDockGroup::partAt(int x, int y) const
{
    const UILook *l = look();
    return l ? l->dockPartAt(localRect(), view(), x, y) : UI_DOCK_PART_NONE;
}

void UIDockGroup::paint(UIPaintContext &ctx)
{
    UIDockPanel **panels;
    int *widths, n = tabs(&panels, &widths), first = _strip.first();
    int last = _strip.lastShown(widths, n, stripRect().w);
    int shown = n > 0 ? last - first + 1 : 0, i;
    const UIString **titles = new const UIString *[shown > 0 ? shown : 1];
    UIDockGroupView v = view();

    for (i = 0; i < shown; i++) {
        titles[i] = &panels[first + i]->title();
        v.current = panels[first + i] == _current ? i : v.current;
    }
    v.titles = titles;
    v.count = shown;
    ctx.look->paintDockGroup(ctx, localRect(), v);
    delete[] titles;
    delete[] panels;
    delete[] widths;
}

/* Floating groups resize from the edges of their frame. */
unsigned UIDockGroup::resizeEdgesAt(int x, int y) const
{
    if (!floating() || partAt(x, y) != UI_DOCK_PART_BORDER) {
        return 0;
    }
    return UIFrameDrag::edgesAt(localRect(), clientRect(), x, y);
}

bool UIDockGroup::edgeAt(int x, int y, UIDockSide *side) const
{
    static const struct {
        unsigned   edge;
        UIDockSide side;
    } EDGES[] = { { UIFrameDrag::EDGE_LEFT, UI_DOCK_LEFT },
                  { UIFrameDrag::EDGE_RIGHT, UI_DOCK_RIGHT },
                  { UIFrameDrag::EDGE_BOTTOM, UI_DOCK_BOTTOM } };
    unsigned edges;
    UIDockSplit *split;
    int bar;
    size_t i;

    if (!docked()) {
        return false;
    }
    edges = UIFrameDrag::edgesAt(localRect(), clientRect(), x, y);
    for (i = 0; i < CORE_ARRAY_COUNT(EDGES); i++) {
        if ((edges & EDGES[i].edge) && UIDockArea::edgeBar(this, EDGES[i].side, &split, &bar)) {
            *side = EDGES[i].side;
            return true;
        }
    }
    /* The row of tabs as the top edge only where it is the line between groups (the retro
     * look's frame: no splitter bar between them); elsewhere the bar is the edge. */
    if (partAt(x, y) == UI_DOCK_PART_STRIP && !tabAt(x, y) && look() &&
        look()->splitterThickness(true) == 0 &&
        UIDockArea::edgeBar(this, UI_DOCK_TOP, &split, &bar)) {
        *side = UI_DOCK_TOP;
        return true;
    }
    return false;
}

void UIDockGroup::dragEdge(UIPoint at)
{
    UIDockSplit *split;
    int bar, along = uiDockSideOrientation(_edgeSide) == UI_HORIZONTAL ? at.x : at.y;
    /* Found again each time: the tree may have changed under the drag. */
    if (UIDockArea::edgeBar(this, _edgeSide, &split, &bar)) {
        _edgeAt += split->splitter()->moveBar(bar, along - _edgeAt);
    }
}

PlatCursor UIDockGroup::cursorAt(int x, int y) const
{
    unsigned edges;
    UIDockSide side = _edgeSide;
    if (_frameDrag.active()) {
        return _frameDrag.cursor();
    }
    if (_press == PRESS_DRAG) {
        return PLAT_CURSOR_MOVE;
    }
    if (_press != PRESS_NONE && _press != PRESS_EDGE) {
        return PLAT_CURSOR_ARROW;
    }
    if (_press == PRESS_EDGE || edgeAt(x, y, &side)) {
        return uiDockSideOrientation(side) == UI_HORIZONTAL ? PLAT_CURSOR_RESIZE_H
                                                            : PLAT_CURSOR_RESIZE_V;
    }
    edges = resizeEdgesAt(x, y);
    if (edges) {
        return UIFrameDrag::cursorFor(edges);
    }
    /* a tab drags; the row away from them moves only a floating group */
    return partAt(x, y) == UI_DOCK_PART_STRIP && (tabAt(x, y) || floating()) ? PLAT_CURSOR_MOVE
                                                                             : PLAT_CURSOR_ARROW;
}

/* ---- Focus and keys ---------------------------------------------------- */

void UIDockGroup::onFocusWithinChanged(bool inside)
{
    UIScreen *s = screen();
    /* As windows do (UIWindow::onFocusWithinChanged). */
    if (!inside && s && !s->activationLeft(this)) {
        return;
    }
    if (_active != inside) {
        _active = inside;
        invalidate();
        _area->groupActivated(this, inside);
    }
}

void UIDockGroup::choose(UIDockPanel *p)
{
    if (p) {
        setCurrent(p);
        p->setFocus();
    }
}

bool UIDockGroup::onKey(const UIKeyEvent &e)
{
    uint32_t mods = e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT);
    if ((_press == PRESS_DRAG || _press == PRESS_FRAME) && e.scancode == PLAT_SCANCODE_ESCAPE) {
        cancelFrameDrag();
        if (_press == PRESS_DRAG) {
            _area->endDrag(UIPoint(), 0, false);
        }
        endPress();
        return true;
    }
    if (mods == PLAT_MOD_CTRL && e.scancode == PLAT_SCANCODE_PAGEDOWN) {
        choose(cycle(1));
        return true;
    }
    if (mods == PLAT_MOD_CTRL && e.scancode == PLAT_SCANCODE_PAGEUP) {
        choose(cycle(-1));
        return true;
    }
    return false;
}

bool UIDockGroup::onContextMenu(int x, int y, bool keyboard)
{
    if (!keyboard && !stripRect().contains(x, y)) {
        return false;
    }
    return _area->openPanelMenu(this, keyboard ? contextMenuPoint() : UIPoint(x, y + 1));
}

UIPoint UIDockGroup::contextMenuPoint() const
{
    UIRect strip = stripRect();
    return UIPoint(strip.x, strip.bottom());
}

UIPoint UIDockGroup::menuPoint() const
{
    return buttonPoint(UI_DOCK_PART_MENU);
}

UIPoint UIDockGroup::buttonPoint(UIDockPart part) const
{
    const UILook *l = look();
    UIRect b = l ? l->dockButtonRect(localRect(), part) : UIRect();
    return l ? UIPoint(b.x, b.bottom()) : contextMenuPoint();
}

/* ---- Mouse ------------------------------------------------------------- */

void UIDockGroup::endPress()
{
    bool repaint = _press == PRESS_BUTTON;
    _press = PRESS_NONE;
    _pressPanel = NULL;
    _button = UI_DOCK_PART_NONE;
    _buttonInside = false;
    _frameDrag.end();
    if (repaint) {
        invalidate();
    }
}

void UIDockGroup::dragFrame(UIPoint inParent)
{
    const UILook *l = look();
    UIRect f = _frameDrag.frameAt(inParent, l ? l->dockMinSize() : UISize(1, 1));
    if (_frameDrag.moving() && parent()) {
        UISize keep = l ? UISize(4 * l->charWidth(), l->lineHeight()) : UISize(4, 1);
        f = UIFrameDrag::keepReachable(f, parent()->localRect(), keep);
    }
    setRect(f);
}

void UIDockGroup::cancelFrameDrag()
{
    if (_frameDrag.active()) {
        setRect(_frameDrag.startFrame());
    }
}

bool UIDockGroup::onMouse(const UIMouseEvent &e)
{
    const UILook *l = look();
    UIDockPart part = partAt(e.x, e.y);
    UIPoint o = screenOrigin(), at(o.x + e.x, o.y + e.y);
    UIPoint inParent(rect().x + e.x, rect().y + e.y);

    if (!l) {
        return false;
    }
    switch (e.kind) {
    case UI_MOUSE_DOWN: {
        UIDockPanel *tab = part == UI_DOCK_PART_STRIP ? tabAt(e.x, e.y) : NULL;
        unsigned edges = resizeEdgesAt(e.x, e.y);
        if (e.button == PLAT_MOUSE_RIGHT) {
            choose(tab);
            return false;   /* the context menu opens on the strip */
        }
        if (e.button != PLAT_MOUSE_LEFT) {
            return part != UI_DOCK_PART_CLIENT;
        }
        if (part == UI_DOCK_PART_STRIP) {   /* a press on its row of tabs chooses it, also
                                             * where it resizes or moves the group */
            choose(tab ? tab : _current);
        }
        if (edges) {
            _press = PRESS_FRAME;
            _frameDrag.begin(rect(), inParent, edges);
            return true;
        }
        if (part == UI_DOCK_PART_STRIP && e.clicks == 2) {
            _area->toggleMaximized(this);
            return true;
        }
        if (edgeAt(e.x, e.y, &_edgeSide)) {
            _press = PRESS_EDGE;
            _edgeAt = uiDockSideOrientation(_edgeSide) == UI_HORIZONTAL ? at.x : at.y;
            return true;
        }
        if (part == UI_DOCK_PART_STRIP && !tab && floating()) {   /* the row, not a tab: */
            _press = PRESS_FRAME;                                 /* only moved, never docked */
            _frameDrag.begin(rect(), inParent, 0);
            return true;
        }
        if (part == UI_DOCK_PART_STRIP && tab) {   /* docked, only a tab is dragged */
            _press = PRESS_TAB;
            _pressPoint = UIPoint(e.x, e.y);
            _pressPanel = tab;
            return true;
        }
        if (part == UI_DOCK_PART_STRIP) {
            return true;   /* the row away from the tabs: chosen, nothing more */
        }
        if (part == UI_DOCK_PART_HIDE || part == UI_DOCK_PART_MENU || part == UI_DOCK_PART_LIST) {
            _press = PRESS_BUTTON;
            _button = part;
            _buttonInside = true;
            invalidate();
            return true;
        }
        return part == UI_DOCK_PART_BORDER;
    }
    case UI_MOUSE_MOVE:
        if (_press == PRESS_TAB) {
            UISize t = l->dockDragThreshold();
            int dx = e.x - _pressPoint.x, dy = e.y - _pressPoint.y;
            UIRect tab = _pressPanel ? tabRect(_pressPanel) : UIRect();
            UIPoint grab(_pressPoint.x - tab.x, _pressPoint.y - tab.y);
            if ((dx >= t.w || -dx >= t.w || dy >= t.h || -dy >= t.h) && _pressPanel &&
                _area->beginDrag(_pressPanel, tab.empty() ? UIPoint() : grab)) {
                _press = PRESS_DRAG;
                if (floating()) {   /* the floating group goes with the pointer */
                    _frameDrag.begin(rect(), UIPoint(rect().x + _pressPoint.x,
                                                     rect().y + _pressPoint.y), 0);
                }
            }
        }
        if (_press == PRESS_DRAG) {
            UIScreen *s = screen();
            if (s && s->captured() != this) {   /* the drag was lost (window focus) */
                cancelFrameDrag();
                _area->endDrag(at, e.modifiers, false);
                endPress();
                return false;
            }
            if (_frameDrag.active()) {
                dragFrame(inParent);
            }
            _area->dragTo(at, e.modifiers);
            return true;
        }
        if (_press == PRESS_FRAME) {
            dragFrame(inParent);
            return true;
        }
        if (_press == PRESS_EDGE) {
            dragEdge(at);
            return true;
        }
        if (_press == PRESS_BUTTON) {
            bool inside = part == _button;
            if (inside != _buttonInside) {
                _buttonInside = inside;
                invalidate();
            }
            return true;
        }
        return _press != PRESS_NONE;
    case UI_MOUSE_UP: {
        Press press = _press;
        UIDockPart button = _buttonInside ? _button : UI_DOCK_PART_NONE;
        if (press == PRESS_NONE) {
            return false;
        }
        endPress();
        if (press == PRESS_DRAG) {
            _area->endDrag(at, e.modifiers, true);   /* may move us away */
        } else if (button == UI_DOCK_PART_HIDE && _current) {
            _area->hidePanel(_current);
        } else if (button == UI_DOCK_PART_MENU) {
            _area->openPanelMenu(this, menuPoint());
        } else if (button == UI_DOCK_PART_LIST) {
            _area->openPanelList(this, buttonPoint(UI_DOCK_PART_LIST));
        }
        return true;
    }
    default:
        return false;
    }
}
