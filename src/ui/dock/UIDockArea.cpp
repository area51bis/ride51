#include "ui/dock/UIDockArea.h"

#include "core/str.h"
#include "ui/UIScreen.h"
#include "ui/dock/UIDockCommands.h"
#include "ui/dock/UIDockDrag.h"
#include "ui/dock/UIDockLayout.h"
#include "ui/widgets/UIPopupMenu.h"

UIDockWindowHost::~UIDockWindowHost()
{
}

/* Default size of a new group beside the documents: characters across,
 * lines down (times the look's units). */
enum { DEFAULT_COLUMNS = 24, DEFAULT_LINES = 8 };

/* ---- Pointer arrays ---------------------------------------------------- */

static int indexIn(const CoreArray *array, const void *item)
{
    size_t i;
    for (i = 0; i < array->count; i++) {
        if (*CORE_ARRAY_AT(array, void *, i) == item) {
            return (int)i;
        }
    }
    return -1;
}

static bool removeFrom(CoreArray *array, const void *item)
{
    int i = indexIn(array, item);
    if (i >= 0) {
        core_array_remove(array, (size_t)i);
    }
    return i >= 0;
}

/* ---- The mark of the drop place ---------------------------------------- */

class UIDockDropMark : public UIWidget {
public:
    UIDockDropMark() { setVisible(false); }
    virtual void paint(UIPaintContext &ctx) { ctx.look->paintDockDrop(ctx, localRect()); }
    virtual bool containsPoint(int x, int y) const
    {
        CORE_UNUSED(x);
        CORE_UNUSED(y);
        return false;   /* the pointer goes through */
    }
};

/* ---- The tab of the dragged panel -------------------------------------- */

class UIDockDragTab : public UIWidget {
public:
    UIDockDragTab() { setVisible(false); }
    void setTitle(const UIString &title)
    {
        _title = title;
        invalidate();
    }
    virtual void paint(UIPaintContext &ctx)
    {
        ctx.look->paintDockDragTab(ctx, localRect(), _title);
    }
    virtual bool containsPoint(int x, int y) const
    {
        CORE_UNUSED(x);
        CORE_UNUSED(y);
        return false;   /* the pointer goes through */
    }

private:
    UIString _title;
};

/* ---- Construction ------------------------------------------------------ */

UIDockArea::UIDockArea(UIWidget *documents)
    : _documents(new UIDockDocuments(documents)), _root(NULL), _maximized(NULL),
      _lastPanel(NULL), _mark(new UIDockDropMark()), _dragTab(new UIDockDragTab()), _drag(NULL),
      _table(NULL), _handler(NULL)
{
    _host = NULL;
    core_array_init(&_panels, sizeof(UIDockPanel *));
    core_array_init(&_floats, sizeof(UIDockGroup *));
    core_array_init(&_windows, sizeof(UIDockGroup *));
    core_array_init(&_hiddenAll, sizeof(UIDockPanel *));
    core_array_init(&_named, sizeof(NamedLayout *));
    setRootNode(_documents);
    addChild(_mark);
    addChild(_dragTab);
    _drag = new UIDockDrag(this);
}

UIDockArea::~UIDockArea()
{
    size_t i;
    /* Children (tree, floating groups, the mark) go with the widget, the
     * panels with their groups; panels in windows come back here first,
     * and panels without a group (hidden in window mode) are deleted. */
    releaseWindows();
    for (i = 0; i < _panels.count; i++) {
        UIDockPanel *p = *CORE_ARRAY_AT(&_panels, UIDockPanel *, i);
        if (!p->parent()) {
            delete p;
        }
    }
    for (i = 0; i < _named.count; i++) {
        delete *CORE_ARRAY_AT(&_named, NamedLayout *, i);
    }
    core_array_fini(&_panels);
    core_array_fini(&_floats);
    core_array_fini(&_windows);
    core_array_fini(&_hiddenAll);
    core_array_fini(&_named);
    delete _drag;
    delete _handler;
}

UIDockPanel *UIDockArea::panel(int index) const
{
    return *CORE_ARRAY_AT(&_panels, UIDockPanel *, (size_t)index);
}

UIDockPanel *UIDockArea::findPanel(const char *id) const
{
    int i;
    for (i = 0; i < panelCount(); i++) {
        if (panel(i)->id().equals(id)) {
            return panel(i);
        }
    }
    return NULL;
}

UIDockGroup *UIDockArea::floatAt(int index) const
{
    return *CORE_ARRAY_AT(&_floats, UIDockGroup *, (size_t)index);
}

UIDockGroup *UIDockArea::windowAt(int index) const
{
    return *CORE_ARRAY_AT(&_windows, UIDockGroup *, (size_t)index);
}

UIDockPanel *UIDockArea::activePanel() const
{
    UIScreen *s = _host && _host->activeScreen() ? _host->activeScreen() : screen();
    UIWidget *w;
    for (w = s ? s->commandFocus() : NULL; w; w = w->parent()) {
        if (indexIn(&_panels, w) >= 0) {
            return static_cast<UIDockPanel *>(w);
        }
    }
    return NULL;
}

UIDockNode *UIDockArea::activeNode() const
{
    UIDockPanel *p = activePanel();
    return p && p->group() ? static_cast<UIDockNode *>(p->group()) : _documents;
}

/* ---- Tree surgery ------------------------------------------------------ */

UIDockArea::Change::Change(UIDockArea *area) : _area(area), _focus(NULL)
{
    UIScreen *s = area->screen();
    _focus = s ? s->focus() : NULL;
}

UIDockArea::Change::~Change()
{
    UIScreen *s = _area->screen();
    if (s && !s->focus() && _focus && _focus->screen() == s && _focus->visibleOnScreen()) {
        s->setFocus(_focus);
    }
}

void UIDockArea::discard(UIWidget *w)
{
    UIScreen *s = screen();
    if (s) {
        s->destroyLater(w);   /* a handler of it may be running */
        return;
    }
    if (w->parent()) {
        w->parent()->removeChild(w);
    }
    delete w;
}

void UIDockArea::setRootNode(UIDockNode *node)
{
    _root = node;
    addChild(node);
    lowerChild(node);   /* everything else stays above */
    node->setRect(localRect());
}

void UIDockArea::replaceNode(UIDockNode *old, UIDockNode *node)
{
    if (old == _root) {
        removeChild(old);
        setRootNode(node);
        return;
    }
    old->parentSplit()->replace(old->parentSplit()->indexOf(old), node);
}

int UIDockArea::extent(const UIWidget *w, UIOrientation o) const
{
    return o == UI_HORIZONTAL ? w->rect().w : w->rect().h;
}

int UIDockArea::defaultSize(UIOrientation o) const
{
    const UILook *l = look();
    if (o == UI_HORIZONTAL) {
        return DEFAULT_COLUMNS * (l ? l->charWidth() : 1);
    }
    return DEFAULT_LINES * (l ? l->lineHeight() : 1);
}

int UIDockArea::minimum(UIOrientation o) const
{
    const UILook *l = look();
    UISize min = l ? l->dockMinSize() : UISize(1, 1);
    return o == UI_HORIZONTAL ? min.w : min.h;
}

static int thicknessOf(const UILook *l)
{
    return l ? l->splitterThickness(true) : 1;   /* dock bars are quiet */
}

void UIDockArea::insertAtEdge(UIDockNode *node, UIDockSide side, int size)
{
    UIOrientation o = uiDockSideOrientation(side);
    UIDockSplit *split;
    UIDockNode *old;
    if (_root->kind() == UI_DOCK_SPLIT && static_cast<UIDockSplit *>(_root)->orientation() == o) {
        split = static_cast<UIDockSplit *>(_root);
        split->insert(uiDockSideFirst(side) ? 0 : split->count(), node, size);
        return;
    }
    old = _root;
    split = new UIDockSplit(o);
    removeChild(old);
    setRootNode(split);
    split->insert(0, old, CORE_MAX(extent(split, o) - size - thicknessOf(look()), 0));
    split->insert(uiDockSideFirst(side) ? 0 : 1, node, size);
}

void UIDockArea::insertBeside(UIDockNode *target, UIDockSide side, UIDockNode *node, int size)
{
    UIOrientation o = uiDockSideOrientation(side);
    UIDockSplit *split = target->parentSplit();
    int bar = thicknessOf(look()), room = extent(target, o);

    if (split && split->orientation() == o) {
        int i = split->indexOf(target);
        /* The target gives the room, unless it holds the documents (the
         * stretch pane, which gives it anyway). */
        if (!(target == _documents || target->isAncestorOf(_documents))) {
            split->setSize(i, CORE_MAX(split->size(i) - size - bar, 0));
        }
        split->insert(uiDockSideFirst(side) ? i : i + 1, node, size);
        return;
    }
    if (target == _root) {
        insertAtEdge(node, side, size);
        return;
    }
    {
        UIDockSplit *wrap = new UIDockSplit(o);
        replaceNode(target, wrap);
        wrap->insert(0, target, CORE_MAX(room - size - bar, 0));
        wrap->insert(uiDockSideFirst(side) ? 0 : 1, node, size);
    }
}

/* Children of `split` that are splits of the same orientation give their
 * children to it, so the tree has no nested splits along one direction. */
void UIDockArea::flatten(UIDockSplit *split)
{
    int i = 0;
    while (i < split->count()) {
        UIDockNode *c = split->child(i);
        UIDockSplit *inner;
        if (c->kind() != UI_DOCK_SPLIT ||
            static_cast<UIDockSplit *>(c)->orientation() != split->orientation()) {
            i++;
            continue;
        }
        inner = static_cast<UIDockSplit *>(split->take(i));
        while (inner->count() > 0) {
            int size = inner->size(0);
            split->insert(i++, inner->take(0), size);
        }
        discard(inner);
    }
}

void UIDockArea::collapse(UIDockSplit *split)
{
    UIDockNode *child;
    UIDockSplit *parent;
    if (split->count() != 1) {
        return;
    }
    child = split->take(0);
    replaceNode(split, child);
    discard(split);
    parent = child->parentSplit();
    if (parent) {
        flatten(parent);
    }
}

void UIDockArea::removeNode(UIDockNode *node)
{
    UIDockSplit *split = node->parentSplit();
    CORE_VERIFY(split != NULL);   /* the root always holds the documents */
    split->take(split->indexOf(node));
    collapse(split);
}

void UIDockArea::dropGroup(UIDockGroup *group)
{
    if (_maximized == group) {
        restore();
    }
    switch (group->placement()) {
    case UIDockGroup::DOCKED:
        removeNode(group);
        break;
    case UIDockGroup::FLOATING:
        removeFrom(&_floats, group);
        break;
    case UIDockGroup::WINDOW:
        removeFrom(&_windows, group);
        _host->closeWindow(group);   /* the group goes with the window */
        return;
    }
    discard(group);
}

void UIDockArea::detachPanel(UIDockPanel *p)
{
    UIDockGroup *group = p->group();
    if (!group) {
        return;
    }
    if (group->floating()) {
        p->_floatFrame = group->rect();
    } else if (group->placement() == UIDockGroup::WINDOW) {
        p->_windowSize = _host->windowSize(group);
    } else if (group->docked() && extent(group, uiDockSideOrientation(p->_anchor)) > 0) {
        p->_dockedSize = extent(group, uiDockSideOrientation(p->_anchor));
    }
    group->takePanel(p);
    if (group->panelCount() == 0) {
        dropGroup(group);
    }
}

UIDockSide UIDockArea::sideOf(const UIDockGroup *group) const
{
    UIRect g = nodeRect(group), d = nodeRect(_documents);
    if (g.right() <= d.x) {
        return UI_DOCK_LEFT;
    }
    if (g.x >= d.right()) {
        return UI_DOCK_RIGHT;
    }
    return g.bottom() <= d.y ? UI_DOCK_TOP : UI_DOCK_BOTTOM;
}

/* The docked group next to the documents on `side`: going up from the
 * documents, the neighbour on that side in the first split along it (a
 * group, or the nearest group of a split there). A group holding only
 * `except`, or a panel apart, does not count. */
UIDockGroup *UIDockArea::sideGroup(UIDockSide side, const UIDockPanel *except) const
{
    UIOrientation o = uiDockSideOrientation(side);
    const UIDockNode *node = _documents;
    while (node->parentSplit()) {
        UIDockSplit *s = node->parentSplit();
        int j = s->indexOf(node) + (uiDockSideFirst(side) ? -1 : 1);
        if (s->orientation() == o && j >= 0 && j < s->count()) {
            /* the group next to it on that side: in a split along the side, the nearest;
             * across it, the first (the top one at the left, IntelliJ's) */
            UIDockNode *n = s->child(j);
            while (n && n->kind() == UI_DOCK_SPLIT) {
                UIDockSplit *inner = static_cast<UIDockSplit *>(n);
                bool along = inner->orientation() == o;
                n = inner->child(along && uiDockSideFirst(side) ? inner->count() - 1 : 0);
            }
            if (n && n->kind() == UI_DOCK_GROUP) {
                UIDockGroup *g = static_cast<UIDockGroup *>(n);
                bool apart = g->panelCount() > 0 && g->panel(0)->apart();
                if (!apart && !(g->panelCount() == 1 && g->panel(0) == except)) {
                    return g;
                }
            }
            return NULL;
        }
        node = s;
    }
    return NULL;
}

void UIDockArea::placeAtSide(UIDockPanel *p, UIDockSide side)
{
    UIOrientation o = uiDockSideOrientation(side);
    UIDockGroup *group;
    int docs;

    detachPanel(p);
    group = p->apart() ? NULL : sideGroup(side, p);
    if (group) {
        group->addPanel(p);
        return;
    }
    docs = extent(_documents, o);
    group = new UIDockGroup(this);
    group->addPanel(p);
    {   /* the size it had docked, else the default; never more than half the documents */
        int size = p->_dockedSize > 0 ? p->_dockedSize : defaultSize(o);
        size = docs > 0 ? CORE_MIN(size, docs / 2) : size;
        /* IntelliJ's: the bottom (and top) panels along the whole edge, the side ones
         * beside the documents, above them */
        if (o == UI_VERTICAL) {
            insertAtEdge(group, side, size);
        } else {
            insertBeside(_documents, side, group, size);
        }
    }
}

void UIDockArea::showMark(const UIRect *r)
{
    if (r) {
        _mark->setRect(*r);
    }
    _mark->setVisible(r != NULL);
}

void UIDockArea::restack()
{
    size_t i;
    for (i = 0; i < _floats.count; i++) {
        raiseChild(*CORE_ARRAY_AT(&_floats, UIDockGroup *, i));
    }
    raiseChild(_mark);
    raiseChild(_dragTab);
}

UISize UIDockArea::titleKeep() const
{
    const UILook *l = look();
    return l ? UISize(4 * l->charWidth(), l->lineHeight()) : UISize(4, 1);
}

UIDockGroup *UIDockArea::addFloat(UIDockPanel *p, const UIRect &frame)
{
    UIDockGroup *g = new UIDockGroup(this, UIDockGroup::FLOATING);
    UIRect r = frame;
    g->addPanel(p);
    core_array_append(&_floats, &g);
    addChild(g);
    restack();
    /* The whole panel inside the area when it fits. */
    if (rect().w > 0 && rect().h > 0) {
        r.w = CORE_MIN(r.w, rect().w);
        r.h = CORE_MIN(r.h, rect().h);
        r.x = CORE_CLAMP(r.x, 0, rect().w - r.w);
        r.y = CORE_CLAMP(r.y, 0, rect().h - r.h);
    }
    g->setRect(r);
    return g;
}

UISize UIDockArea::defaultWindowSize() const
{
    return UISize(2 * defaultSize(UI_HORIZONTAL), 2 * defaultSize(UI_VERTICAL));
}

void UIDockArea::addWindow(UIDockPanel *p)
{
    UIDockGroup *g;
    UISize size = p->_windowSize.w > 0 && p->_windowSize.h > 0 ? p->_windowSize
                                                               : defaultWindowSize();
    if (p->_hidden) {
        return;   /* opens when shown */
    }
    g = new UIDockGroup(this, UIDockGroup::WINDOW);
    g->addPanel(p);
    if (_host->openWindow(g, p->title().cStr(), size)) {
        core_array_append(&_windows, &g);
        return;
    }
    g->takePanel(p);   /* no window: it floats */
    delete g;
    p->_mode = UI_DOCK_MODE_FLOAT;
    addFloat(p, p->_floatFrame.empty() ? defaultFloatFrame(p) : p->_floatFrame);
}

void UIDockArea::refreshWindows()
{
    int i;
    for (i = 0; i < panelCount(); i++) {
        UIDockPanel *p = panel(i);
        if (p->_mode != UI_DOCK_MODE_WINDOW) {
            continue;
        }
        if (p->_hidden && p->group()) {
            detachPanel(p);   /* closes its window */
        } else if (!p->_hidden && !p->group()) {
            addWindow(p);
        }
    }
}

void UIDockArea::releaseWindows()
{
    while (_windows.count > 0) {
        UIDockGroup *g = *CORE_ARRAY_AT(&_windows, UIDockGroup *, _windows.count - 1);
        detachPanel(g->panel(0));
    }
}

void UIDockArea::activateScreenOf(const UIWidget *w)
{
    if (_host && w->screen()) {
        _host->activateScreen(w->screen());
    }
}

void UIDockArea::place(UIDockPanel *p)
{
    if (p->_mode == UI_DOCK_MODE_WINDOW && !_host) {
        p->_mode = UI_DOCK_MODE_FLOAT;   /* no windows here */
    }
    if (p->_mode == UI_DOCK_MODE_WINDOW) {
        addWindow(p);
        return;
    }
    if (p->_mode == UI_DOCK_MODE_FLOAT) {
        addFloat(p, p->_floatFrame.empty() ? defaultFloatFrame(p) : p->_floatFrame);
        return;
    }
    p->_mode = UI_DOCK_MODE_DOCKED;
    placeAtSide(p, p->_anchor);
}

void UIDockArea::clearLayout()
{
    int i;
    restore();
    for (i = 0; i < panelCount(); i++) {
        detachPanel(panel(i));
    }
    if (_root != _documents) {
        UIDockSplit *s = _documents->parentSplit();
        UIDockNode *old = _root;
        s->take(s->indexOf(_documents));
        _root = NULL;
        discard(old);
        setRootNode(_documents);
    }
}

/* ---- Refreshing -------------------------------------------------------- */

/* Updates what shows below `node`; returns whether anything of it does. */
bool UIDockArea::refreshNode(UIDockNode *node)
{
    UIDockSplit *s;
    bool any = false;
    int stretch = -1, i;

    switch (node->kind()) {
    case UI_DOCK_DOCUMENTS:
        return true;
    case UI_DOCK_GROUP:
        static_cast<UIDockGroup *>(node)->refreshCurrent();
        return node->hasVisibleContent();
    case UI_DOCK_SPLIT:
        s = static_cast<UIDockSplit *>(node);
        for (i = 0; i < s->count(); i++) {
            UIDockNode *c = s->child(i);
            bool shown = refreshNode(c);
            s->splitter()->setMinimumSize(i, minimum(s->orientation()));
            s->splitter()->setPaneShown(i, shown);
            if (c == _documents || c->isAncestorOf(_documents)) {
                stretch = i;
            }
            any = any || shown;
        }
        /* The documents absorb changes of size; elsewhere they are shared. */
        s->splitter()->setStretchPane(stretch);
        return any;
    }
    return false;
}

/* Docked panels remember the side they are on (they go back there after
 * floating). */
void UIDockArea::refreshSides()
{
    int i;
    if (_maximized || rect().w <= 0 || rect().h <= 0) {
        return;
    }
    for (i = 0; i < panelCount(); i++) {
        UIDockGroup *g = panel(i)->group();
        if (g && g->docked() && g->visibleOnScreen()) {
            panel(i)->_anchor = sideOf(g);
        }
    }
}

void UIDockArea::refresh()
{
    size_t i;
    refreshWindows();
    refreshNode(_root);
    for (i = 0; i < _floats.count; i++) {
        UIDockGroup *g = *CORE_ARRAY_AT(&_floats, UIDockGroup *, i);
        g->refreshCurrent();
        g->setVisible(g->hasVisibleContent());
    }
    layout();
    refreshSides();
}

void UIDockArea::bringForward(UIDockPanel *p)
{
    if (p->group()->floating()) {
        raiseChild(p->group());
        restack();
    }
    p->group()->setCurrent(p);
}

void UIDockArea::focusPanel(UIDockPanel *p)
{
    bringForward(p);
    activateScreenOf(p);
    p->setFocus();
}

void UIDockArea::focusDocuments()
{
    UIScreen *s = screen();
    UIWidget *top = documents()->lastChild();
    activateScreenOf(this);
    if (documents()->focusable() && documents()->setFocus()) {
        return;   /* one widget of the application's (UI_DOCUMENTS_WIDGET) */
    }
    if (top && top->visible() && top->setFocus()) {
        return;
    }
    if (s) {
        s->focusFirstIn(documents());
    }
}

void UIDockArea::activatePanel(UIDockPanel *p)
{
    if (p->hidden()) {
        showPanel(p);
    } else {
        focusPanel(p);
    }
}

void UIDockArea::groupChanged(UIDockGroup *group)
{
    CORE_UNUSED(group);
}

void UIDockArea::groupActivated(UIDockGroup *group, bool active)
{
    if (active) {
        _lastPanel = group->current();
    }
}

/* ---- Panels ------------------------------------------------------------ */

void UIDockArea::addPanel(UIDockPanel *p)
{
    Change change(this);
    CORE_VERIFY(!findPanel(p->id().cStr()));
    core_array_append(&_panels, &p);
    p->_hidden = !p->_shownByDefault;
    placeAtSide(p, p->_anchor);
    refresh();
    registerCommand(p);
}

void UIDockArea::showPanel(UIDockPanel *p)
{
    revealPanel(p);
    activateScreenOf(p);
    p->setFocus();
}

void UIDockArea::revealPanel(UIDockPanel *p)
{
    Change change(this);
    if (_maximized && !_maximized->isAncestorOf(p)) {
        restore();
    }
    p->_hidden = false;
    removeFrom(&_hiddenAll, p);
    refresh();
    bringForward(p);
}

void UIDockArea::hidePanel(UIDockPanel *p)
{
    UIScreen *s = screen(), *ps = p->screen();
    bool hadFocus;
    if (p->_hidden) {
        return;
    }
    hadFocus = ps && ps->focus() && (p == ps->focus() || p->isAncestorOf(ps->focus()));
    if (_maximized && _maximized->isAncestorOf(p) && p->group()->visibleCount() == 1) {
        restore();
    }
    p->_hidden = true;
    refresh();
    if (hadFocus || (s && !s->focus())) {
        focusDocuments();
    }
}

void UIDockArea::togglePanel(UIDockPanel *p)
{
    if (!p->hidden() && activePanel() == p) {
        hidePanel(p);
    } else {
        showPanel(p);
    }
}

void UIDockArea::toggleHideAll()
{
    UIScreen *s = screen();
    int i;
    if (_hiddenAll.count > 0) {
        for (i = 0; i < (int)_hiddenAll.count; i++) {
            (*CORE_ARRAY_AT(&_hiddenAll, UIDockPanel *, (size_t)i))->_hidden = false;
        }
        core_array_clear(&_hiddenAll);
        refresh();
        return;
    }
    restore();
    for (i = 0; i < panelCount(); i++) {
        UIDockPanel *p = panel(i);
        if (!p->hidden() && p->_mode == UI_DOCK_MODE_DOCKED) {
            p->_hidden = true;
            core_array_append(&_hiddenAll, &p);
        }
    }
    refresh();
    if (s && !s->focus()) {
        focusDocuments();
    }
}

/* ---- Modes and places -------------------------------------------------- */

void UIDockArea::setMode(UIDockPanel *p, UIDockMode mode)
{
    Change change(this);
    if (mode == UI_DOCK_MODE_WINDOW && !_host) {
        mode = UI_DOCK_MODE_FLOAT;   /* no windows here */
    }
    if (p->_mode == mode || mode == UI_DOCK_MODE_COUNT) {
        return;
    }
    restore();
    if (mode == UI_DOCK_MODE_FLOAT && p->group() && p->group()->docked() &&
        p->group()->visibleOnScreen() && p->_floatFrame.empty()) {
        p->_floatFrame = defaultFloatFrame(p);   /* over its place */
    }
    detachPanel(p);
    p->_mode = mode;
    p->_hidden = false;
    place(p);
    refresh();
    focusPanel(p);
}

void UIDockArea::moveToGroup(UIDockPanel *p, UIDockGroup *group, int tab)
{
    Change change(this);
    restore();
    if (p->group() != group) {
        detachPanel(p);
    }
    p->_mode = UI_DOCK_MODE_DOCKED;
    p->_hidden = false;
    group->placePanel(p, tab < 0 ? group->visibleCount() : tab);
    refresh();
    focusPanel(p);
}

void UIDockArea::dockBeside(UIDockPanel *p, UIDockNode *node, UIDockSide side)
{
    UIOrientation o = uiDockSideOrientation(side);
    UIDockGroup *group;
    int size;
    Change change(this);

    if (side == UI_DOCK_CENTER) {
        if (node->kind() == UI_DOCK_GROUP) {
            moveToGroup(p, static_cast<UIDockGroup *>(node));
        }
        return;
    }
    if (node == p->group() && p->group()->panelCount() == 1) {
        return;   /* beside itself */
    }
    restore();
    size = node == _documents ? CORE_MIN(defaultSize(o), extent(node, o) / 2)
                              : extent(node, o) / 2;
    detachPanel(p);
    p->_mode = UI_DOCK_MODE_DOCKED;
    p->_hidden = false;
    group = new UIDockGroup(this);
    group->addPanel(p);
    insertBeside(node, side, group, size);
    refresh();
    focusPanel(p);
}

void UIDockArea::dockAtEdge(UIDockPanel *p, UIDockSide side)
{
    UIOrientation o = uiDockSideOrientation(side);
    UIDockGroup *group;
    int size = CORE_MIN(defaultSize(o), extent(_root, o) / 3);
    Change change(this);

    if (side == UI_DOCK_CENTER) {
        return;
    }
    restore();
    detachPanel(p);
    p->_mode = UI_DOCK_MODE_DOCKED;
    p->_hidden = false;
    group = new UIDockGroup(this);
    group->addPanel(p);
    insertAtEdge(group, side, size);
    refresh();
    focusPanel(p);
}

void UIDockArea::floatPanel(UIDockPanel *p, const UIRect &frame)
{
    Change change(this);
    restore();
    detachPanel(p);
    p->_mode = UI_DOCK_MODE_FLOAT;
    p->_hidden = false;
    addFloat(p, frame);
    refresh();
    focusPanel(p);
}

void UIDockArea::resetLayout()
{
    int i;
    Change change(this);
    clearLayout();
    core_array_clear(&_hiddenAll);
    for (i = 0; i < panelCount(); i++) {
        UIDockPanel *p = panel(i);
        p->_hidden = !p->_shownByDefault;
        p->_mode = UI_DOCK_MODE_DOCKED;
        p->_anchor = p->_defaultSide;
        p->_floatFrame = UIRect();
        p->_windowSize = UISize();
        p->_dockedSize = 0;
        placeAtSide(p, p->_anchor);
    }
    refresh();
    focusDocuments();
}

/* ---- Maximize, sizes, focus -------------------------------------------- */

void UIDockArea::maximize(UIDockNode *node)
{
    UIDockNode *n;
    Change change(this);
    if (node->kind() == UI_DOCK_GROUP && !static_cast<UIDockGroup *>(node)->docked()) {
        return;
    }
    restore();
    for (n = node; n->parentSplit(); n = n->parentSplit()) {
        n->parentSplit()->splitter()->setSolo(n->parentSplit()->indexOf(n));
    }
    _maximized = node;
    if (node->kind() == UI_DOCK_GROUP) {
        static_cast<UIDockGroup *>(node)->setMaximized(true);
    }
}

void UIDockArea::restore()
{
    UIDockNode *n;
    Change change(this);
    if (!_maximized) {
        return;
    }
    for (n = _maximized; n->parentSplit(); n = n->parentSplit()) {
        n->parentSplit()->splitter()->setSolo(-1);
    }
    if (_maximized->kind() == UI_DOCK_GROUP) {
        static_cast<UIDockGroup *>(_maximized)->setMaximized(false);
    }
    _maximized = NULL;
}

void UIDockArea::toggleMaximized(UIDockNode *node)
{
    if (_maximized == node) {
        restore();
    } else {
        maximize(node);
    }
}

bool UIDockArea::edgeBar(const UIDockNode *node, UIDockSide side, UIDockSplit **split,
                         int *bar)
{
    UIOrientation o = uiDockSideOrientation(side);
    bool leading = uiDockSideFirst(side);   /* the edge before the node */
    const UIDockNode *n;

    if (side == UI_DOCK_CENTER) {
        return false;
    }
    for (n = node; n->parentSplit(); n = n->parentSplit()) {
        UIDockSplit *s = n->parentSplit();
        int i = s->indexOf(n), j = -1, k;
        if (s->orientation() != o) {
            continue;
        }
        /* The bar before pane j: this pane (leading edge) or the next shown
         * one (trailing edge). */
        for (k = leading ? i - 1 : i + 1; k >= 0 && k < s->count() && j < 0;
             k += leading ? -1 : 1) {
            j = s->child(k)->visible() ? (leading ? i : k) : -1;
        }
        if (j >= 0) {
            *split = s;
            *bar = j;
            return true;
        }
    }
    return false;
}

/* Whether every part of a node's top edge is a group's frame. */
static bool framedTop(const UIDockNode *node)
{
    const UIDockSplit *s;
    int i;
    bool framed = true, first = true;
    if (node->kind() != UI_DOCK_SPLIT) {
        return node->kind() == UI_DOCK_GROUP;
    }
    s = static_cast<const UIDockSplit *>(node);
    for (i = 0; i < s->count() && framed; i++) {
        const UIDockNode *c = s->child(i);
        if (!c->visible() || (s->orientation() == UI_VERTICAL && !first)) {
            continue;   /* one above the other: only the first is at the top */
        }
        framed = framedTop(c);
        first = false;
    }
    return framed && !first;
}

bool UIDockArea::framedBelow(const UIDockNode *node)
{
    UIDockSplit *s;
    int bar;
    return edgeBar(node, UI_DOCK_BOTTOM, &s, &bar) && framedTop(s->child(bar));
}

bool UIDockArea::stretch(UIDockPanel *p, UIDockSide direction)
{
    /* The side across from each one. */
    static const UIDockSide OPPOSITE[] = { UI_DOCK_RIGHT, UI_DOCK_LEFT, UI_DOCK_BOTTOM,
                                           UI_DOCK_TOP, UI_DOCK_CENTER };
    UIOrientation o = uiDockSideOrientation(direction);
    const UILook *l = look();
    int step = !l ? 1 : o == UI_HORIZONTAL ? l->charWidth() : l->lineHeight();
    UIDockGroup *g = p->group();
    UIDockSplit *s;
    int bar;

    if (!g || !g->docked()) {
        return false;
    }
    /* First the edge on the side of the direction, then the opposite one. */
    if (edgeBar(g, direction, &s, &bar) || edgeBar(g, OPPOSITE[direction], &s, &bar)) {
        s->splitter()->moveBar(bar, uiDockSideFirst(direction) ? -step : step);
        return true;
    }
    return false;
}

bool UIDockArea::fitPanel(UIDockPanel *p, const UISize &content)
{
    UIDockGroup *g;
    bool fits = true;
    int k;
    revealPanel(p);
    g = p->group();
    if (!g || !p->content()) {
        return false;
    }
    for (k = 0; k < 2; k++) {
        UIOrientation o = (UIOrientation)k;
        int want = o == UI_HORIZONTAL ? content.w : content.h;
        int need = want - extent(p->content(), o);
        UIDockNode *n;
        if (need <= 0) {
            continue;
        }
        if (!g->docked()) {
            UIRect r = g->rect();
            if (o == UI_HORIZONTAL) {
                r.w = CORE_MIN(r.w + need, rect().w);
                r.x = CORE_CLAMP(r.x, 0, rect().w - r.w);
            } else {
                r.h = CORE_MIN(r.h + need, rect().h);
                r.y = CORE_CLAMP(r.y, 0, rect().h - r.h);
            }
            g->setRect(r);
        }
        /* docked: its branch in each split along `o`, from the nearest, grows; each split
         * takes the room from its stretch pane (the documents) first, then the nearest */
        for (n = g; g->docked() && need > 0 && n->parentSplit();) {
            UIDockSplit *s = n->parentSplit();
            if (s->orientation() == o && s->splitter()->growPane(s->indexOf(n), need) > 0) {
                /* an outer split gives its room to its stretch pane (the documents): from
                 * the nearest split again, so that one gives it to the panel */
                need = want - extent(p->content(), o);
                n = g;
                continue;
            }
            n = s;
        }
        fits = fits && extent(p->content(), o) >= want;
    }
    return fits;
}

/* The places the focus cycles through, in the order they show: the
 * current panels of the docked groups and the documents (when they have
 * something to focus). */
void UIDockArea::focusTargets(UIDockNode *node, CoreArray *out) const
{
    UIWidget *w = NULL;
    int i;
    switch (node->kind()) {
    case UI_DOCK_SPLIT:
        for (i = 0; i < static_cast<UIDockSplit *>(node)->count(); i++) {
            focusTargets(static_cast<UIDockSplit *>(node)->child(i), out);
        }
        return;
    case UI_DOCK_GROUP:
        w = static_cast<UIDockGroup *>(node)->current();
        break;
    case UI_DOCK_DOCUMENTS:
        w = documents()->lastChild() ? node : NULL;
        break;
    }
    if (w && node->visibleOnScreen()) {
        core_array_append(out, &w);
    }
}

void UIDockArea::focusNext(bool forward)
{
    UIDockPanel *active = activePanel();
    UIWidget *current = active ? static_cast<UIWidget *>(active) : _documents;
    CoreArray targets;   /* UIWidget*: panels, or the documents node */
    int i, at = -1, n;

    core_array_init(&targets, sizeof(UIWidget *));
    focusTargets(_root, &targets);
    for (i = 0; i < panelCount(); i++) {
        UIDockPanel *p = panel(i);
        UIWidget *w = p;
        if (!p->hidden() && p->group() && !p->group()->docked()) {
            core_array_append(&targets, &w);
        }
    }
    n = (int)targets.count;
    for (i = 0; i < n; i++) {
        at = *CORE_ARRAY_AT(&targets, UIWidget *, (size_t)i) == current ? i : at;
    }
    if (n > 0) {
        UIWidget *w;
        i = at < 0 ? (forward ? 0 : n - 1) : (at + (forward ? 1 : n - 1)) % n;
        w = *CORE_ARRAY_AT(&targets, UIWidget *, (size_t)i);
        if (w == _documents) {
            focusDocuments();
        } else {
            focusPanel(static_cast<UIDockPanel *>(w));
        }
    }
    core_array_fini(&targets);
}

/* ---- Geometry ---------------------------------------------------------- */

UIRect UIDockArea::nodeRect(const UIWidget *node) const
{
    UIPoint a = screenOrigin(), n = node->screenOrigin();
    return UIRect(n.x - a.x, n.y - a.y, node->rect().w, node->rect().h);
}

UIRect UIDockArea::defaultFloatFrame(const UIDockPanel *p) const
{
    const UILook *l = look();
    UIRect tree = localRect();
    UIDockGroup *g = p->group();
    int dx = l ? 2 * l->charWidth() : 2, dy = l ? l->lineHeight() : 1;
    int w = CORE_MIN(2 * defaultSize(UI_HORIZONTAL), tree.w);
    int h = CORE_MIN(2 * defaultSize(UI_VERTICAL), tree.h);
    if (g && g->docked() && g->visibleOnScreen() && g->rect().w > 0) {
        UIRect r = nodeRect(g);   /* over its place, no larger than a floating panel is */
        return UIRect(r.x + dx, r.y + dy, CORE_MIN(r.w, w), CORE_MIN(r.h, h));
    }
    return UIRect(tree.x + (tree.w - w) / 2, tree.y + (tree.h - h) / 2, w, h);
}

void UIDockArea::convertUnits(const UIStyleChange &change)
{
    size_t i;
    UIWidget::convertUnits(change);
    for (i = 0; i < _panels.count; i++) {
        UIDockPanel *p = *CORE_ARRAY_AT(&_panels, UIDockPanel *, i);
        if (!p->parent()) {
            p->convertUnits(change);
        }
        p->_floatFrame = change.units.rect(p->_floatFrame);
        p->_windowSize = change.units.size(p->_windowSize);
        p->_dockedSize = uiDockSideOrientation(p->_anchor) == UI_HORIZONTAL
                             ? change.units.x(p->_dockedSize) : change.units.y(p->_dockedSize);
    }
}

void UIDockArea::layout()
{
    size_t i;
    if (_root) {
        _root->setRect(localRect());
    }
    for (i = 0; i < _floats.count; i++) {
        UIDockGroup *g = *CORE_ARRAY_AT(&_floats, UIDockGroup *, i);
        g->setRect(UIFrameDrag::keepReachable(g->rect(), localRect(), titleKeep()));
    }
}

/* ---- Dragging ---------------------------------------------------------- */

bool UIDockArea::beginDrag(UIDockPanel *p, UIPoint grab)
{
    if (!_drag->begin(p)) {
        return false;
    }
    _grab = grab;
    _dragTab->setTitle(p->title());
    return true;
}

void UIDockArea::dragTo(UIPoint screenPoint, uint32_t modifiers)
{
    UIPoint o = screenOrigin(), at(screenPoint.x - o.x, screenPoint.y - o.y);
    const UILook *l = look();
    _drag->moveTo(at, modifiers);
    if (l && !_drag->floating()) {   /* a floating one moves its whole group */
        UISize size = l->dockDragTabSize(_drag->panel()->title());
        _dragTab->setRect(UIRect(at.x - _grab.x, at.y - _grab.y, size.w, size.h));
        _dragTab->setVisible(true);
        raiseChild(_dragTab);
    }
}

void UIDockArea::endDrag(UIPoint screenPoint, uint32_t modifiers, bool drop)
{
    UIPoint o = screenOrigin();
    _dragTab->setVisible(false);
    _drag->finish(UIPoint(screenPoint.x - o.x, screenPoint.y - o.y), modifiers, drop);
}

bool UIDockArea::dragging() const
{
    return _drag->active();
}

UIDockDrop UIDockArea::dropAt(UIPoint local, uint32_t modifiers) const
{
    return _drag->dropAt(local, modifiers);
}

bool UIDockArea::onKey(const UIKeyEvent &e)
{
    if (_drag->active() && e.scancode == PLAT_SCANCODE_ESCAPE) {
        _drag->finish(UIPoint(), e.modifiers, false);   /* the sources notice */
        return true;
    }
    return false;
}

/* ---- Commands and menus ------------------------------------------------ */

void UIDockArea::panelCommandId(const UIDockPanel *p, CoreStrBuf *out)
{
    core_strbuf_clear(out);
    core_strbuf_append_fmt(out, "%s%s", UIDockCommands::PANEL_PREFIX, p->id().cStr());
}

void UIDockArea::registerCommand(UIDockPanel *p)
{
    CoreStrBuf id;
    if (!_table) {
        return;
    }
    core_strbuf_init(&id);
    panelCommandId(p, &id);
    if (_table->exists(core_strbuf_cstr(&id))) {
        p->_command = _table->setHandler(core_strbuf_cstr(&id), _handler);
    } else {
        p->_command = _table->add(core_strbuf_cstr(&id), p->_marked.cStr(), p->shortcut(),
                                  _handler);
    }
    core_strbuf_fini(&id);
}

void UIDockArea::setCommands(UICommandTable *table)
{
    int i;
    _table = table;
    if (!_handler) {
        _handler = new UIDockCommands(this);
    }
    _handler->addCommands(*table);
    for (i = 0; i < panelCount(); i++) {
        registerCommand(panel(i));
    }
}

UIMenu *UIDockArea::createPanelsMenu(const char *label) const
{
    UIMenu *menu = new UIMenu(label);
    int i;
    for (i = 0; i < panelCount(); i++) {
        if (!panel(i)->_command.empty()) {
            menu->addCommand(panel(i)->_command);
        }
    }
    return menu;
}

UIMenu *UIDockArea::createDockMenu(const char *label) const
{
    return UIDockCommands::dockMenu(label, createPanelsMenu("&Panels"));
}

bool UIDockArea::openPanelMenu(UIWidget *owner, UIPoint at)
{
    if (!_table || !activePanel()) {
        return false;
    }
    return UIPopupMenu::show(owner, UIDockCommands::panelMenu(), at);
}

bool UIDockArea::openPanelList(UIDockGroup *group, UIPoint at)
{
    UIMenu *list;
    int i;
    if (!_table) {
        return false;
    }
    list = new UIMenu("");
    for (i = 0; i < group->panelCount(); i++) {
        UIDockPanel *p = group->panel(i);
        if (!p->hidden() && p != group->current()) {
            list->addCommand(p->command());
        }
    }
    return UIPopupMenu::show(group, list, at);
}

/* ---- Layouts ----------------------------------------------------------- */

void UIDockArea::writeLayout(CoreJsonWriter *w) const
{
    UIDockLayout::write(*this, w);
    UIDockLayout::writeStore(*this, w);
}

UIDockLayoutResult UIDockArea::readLayout(const CoreJsonValue *doc)
{
    Change change(this);
    UIDockLayout::readStore(*this, doc);
    return UIDockLayout::read(*this, doc);
}

bool UIDockArea::checkLayout(CoreStrBuf *why) const
{
    return UIDockLayout::check(*this, why);
}

void UIDockArea::serialize(CoreStrBuf *out) const
{
    CoreJsonWriter w;
    core_strbuf_clear(out);
    core_json_writer_init(&w, out, 0);
    core_json_write_begin_object(&w);
    UIDockLayout::write(*this, &w);
    core_json_write_end_object(&w);
}

bool UIDockArea::applyLayoutText(const UIString &json)
{
    CoreArena arena;
    const CoreJsonValue *doc;
    UIDockLayoutResult r = UI_DOCK_LAYOUT_DEFAULT;
    Change change(this);
    core_arena_init(&arena, 0);
    doc = core_json_parse(&arena, json.cStr(), json.length(), NULL, NULL);
    if (doc) {
        r = UIDockLayout::read(*this, doc);
    }
    core_arena_fini(&arena);
    return doc && r != UI_DOCK_LAYOUT_DEFAULT;
}

void UIDockArea::storeDefaultLayout()
{
    CoreStrBuf text;
    core_strbuf_init(&text);
    serialize(&text);
    _defaultLayout.set(core_strbuf_cstr(&text), text.len);
    core_strbuf_fini(&text);
}

void UIDockArea::restoreDefaultLayout()
{
    if (_defaultLayout.empty() || !applyLayoutText(_defaultLayout)) {
        resetLayout();
    }
}

void UIDockArea::saveNamedLayout(const char *name)
{
    CoreStrBuf text;
    NamedLayout *n = NULL;
    size_t i;
    for (i = 0; i < _named.count && !n; i++) {
        NamedLayout *k = *CORE_ARRAY_AT(&_named, NamedLayout *, i);
        n = k->name.equals(name) ? k : NULL;
    }
    if (!n) {
        n = new NamedLayout;
        n->name.set(name);
        core_array_append(&_named, &n);
    }
    core_strbuf_init(&text);
    serialize(&text);
    n->json.set(core_strbuf_cstr(&text), text.len);
    core_strbuf_fini(&text);
}

const UIString &UIDockArea::namedLayoutName(int index) const
{
    return (*CORE_ARRAY_AT(&_named, NamedLayout *, (size_t)index))->name;
}

bool UIDockArea::applyNamedLayout(int index)
{
    return applyLayoutText((*CORE_ARRAY_AT(&_named, NamedLayout *, (size_t)index))->json);
}

void UIDockArea::deleteNamedLayout(int index)
{
    delete *CORE_ARRAY_AT(&_named, NamedLayout *, (size_t)index);
    core_array_remove(&_named, (size_t)index);
}
