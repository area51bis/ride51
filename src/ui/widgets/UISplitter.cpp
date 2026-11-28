#include "ui/widgets/UISplitter.h"

#include <limits.h>

/* ---- The bars ---------------------------------------------------------- */

class UISplitterBar : public UIWidget {
public:
    explicit UISplitterBar(UISplitter *owner) : _owner(owner), _dragging(false), _grab(0)
    {
        setFocusable(owner->_barsFocusable);
    }

    virtual void paint(UIPaintContext &ctx)
    {
        UISplitterView v;
        v.orientation = _owner->_orientation;
        v.active = _dragging || hasFocus();
        v.enabled = effectivelyEnabled();
        v.lined = _owner->_linedBars;
        ctx.look->paintSplitter(ctx, localRect(), v);
    }

    virtual PlatCursor cursorAt(int x, int y) const
    {
        CORE_UNUSED(x);
        CORE_UNUSED(y);
        return _owner->_orientation == UI_HORIZONTAL ? PLAT_CURSOR_RESIZE_H
                                                     : PLAT_CURSOR_RESIZE_V;
    }

    virtual bool onKey(const UIKeyEvent &e)
    {
        bool across = _owner->_orientation == UI_HORIZONTAL;
        const UILook *l = look();
        int unit = !l ? 1 : across ? l->charWidth() : l->lineHeight();
        int step = unit * ((e.modifiers & PLAT_MOD_CTRL) ? 5 : 1);
        switch (e.scancode) {
        case PLAT_SCANCODE_LEFT:
        case PLAT_SCANCODE_UP:
            if ((e.scancode == PLAT_SCANCODE_LEFT) != across) {
                return false;
            }
            move(-step);
            return true;
        case PLAT_SCANCODE_RIGHT:
        case PLAT_SCANCODE_DOWN:
            if ((e.scancode == PLAT_SCANCODE_RIGHT) != across) {
                return false;
            }
            move(step);
            return true;
        case PLAT_SCANCODE_HOME:
            move(-INT_MAX / 2);
            return true;
        case PLAT_SCANCODE_END:
            move(INT_MAX / 2);
            return true;
        default:
            return false;
        }
    }

    virtual bool onMouse(const UIMouseEvent &e)
    {
        bool across = _owner->_orientation == UI_HORIZONTAL;
        int along = across ? e.x : e.y;
        switch (e.kind) {
        case UI_MOUSE_DOWN:
            if (e.button != PLAT_MOUSE_LEFT) {
                return false;
            }
            _dragging = true;
            _grab = along;
            invalidate();
            return true;
        case UI_MOUSE_MOVE:
            if (_dragging && along != _grab) {
                move(along - _grab);
            }
            return _dragging;
        case UI_MOUSE_UP:
            if (!_dragging) {
                return false;
            }
            _dragging = false;
            invalidate();
            return true;
        default:
            return false;
        }
    }

private:
    UISplitter *_owner;
    bool        _dragging;
    int         _grab;   /* pointer offset inside the bar */

    void move(int delta)
    {
        int i;
        for (i = 1; i < _owner->paneCount(); i++) {
            if (_owner->at(i).bar == this) {
                _owner->moveBar(i, delta);
                return;
            }
        }
    }
};

/* ---- The splitter ------------------------------------------------------ */

UISplitter::UISplitter(UIOrientation orientation)
    : _orientation(orientation), _stretch(STRETCH_LAST), _solo(-1), _barsFocusable(true),
      _quietBars(false), _linedBars(false)
{
    core_array_init(&_panes, sizeof(Pane));
}

UISplitter::~UISplitter()
{
    core_array_fini(&_panes);   /* panes and bars are children */
}

UIWidget *UISplitter::pane(int index) const
{
    return at(index).widget;
}

int UISplitter::indexOf(const UIWidget *pane) const
{
    int i;
    for (i = 0; i < paneCount(); i++) {
        if (at(i).widget == pane) {
            return i;
        }
    }
    return -1;
}

/* Child order (painting and Tab): pane, bar, pane, bar, pane… */
void UISplitter::relinkChildren()
{
    int i;
    for (i = 0; i < paneCount(); i++) {
        if (at(i).bar) {
            raiseChild(at(i).bar);
        }
        raiseChild(at(i).widget);
    }
}

void UISplitter::insertPane(int index, UIWidget *pane, int size)
{
    Pane p;
    CORE_ASSERT(index >= 0 && index <= paneCount());
    p.widget = pane;
    p.bar = NULL;
    p.size = CORE_MAX(size, 0);
    p.shown = p.size;
    p.min = 1;
    p.visible = true;
    core_array_insert(&_panes, (size_t)index, &p);
    addChild(pane);
    /* Every pane but the first has a bar before it. */
    if (index == 0 && paneCount() > 1) {
        at(1).bar = new UISplitterBar(this);
        addChild(at(1).bar);
    } else if (index > 0) {
        at(index).bar = new UISplitterBar(this);
        addChild(at(index).bar);
    }
    if (_stretch != STRETCH_LAST && _stretch >= index) {
        _stretch++;
    }
    if (_solo >= index) {
        _solo++;
    }
    relinkChildren();
    layout();
}

UIWidget *UISplitter::takePane(int index)
{
    Pane p = at(index);
    UISplitterBar *bar = p.bar;

    core_array_remove(&_panes, (size_t)index);
    removeChild(p.widget);
    p.widget->setVisible(true);   /* the splitter no longer decides */
    if (!bar && paneCount() > 0) {
        bar = at(0).bar;          /* the new first pane loses its bar */
        at(0).bar = NULL;
    }
    if (bar) {
        removeChild(bar);
        delete bar;
    }
    if (_stretch != STRETCH_LAST && _stretch >= index) {
        _stretch = _stretch == index ? STRETCH_LAST : _stretch - 1;
    }
    if (_solo >= index) {
        _solo = _solo == index ? -1 : _solo - 1;
    }
    layout();
    return p.widget;
}

UIWidget *UISplitter::replacePane(int index, UIWidget *pane)
{
    UIWidget *old = at(index).widget;
    removeChild(old);
    old->setVisible(true);
    at(index).widget = pane;
    addChild(pane);
    relinkChildren();
    layout();
    return old;
}

void UISplitter::setPanes(UIWidget *first, UIWidget *second)
{
    while (paneCount() > 0) {
        delete takePane(paneCount() - 1);
    }
    if (first) {
        addPane(first, 0);
    }
    if (second) {
        addPane(second, 0);
    }
}

int UISplitter::paneSize(int index) const
{
    if (index < 0 || index >= paneCount()) {
        return 0;
    }
    return length() > 0 ? at(index).shown : at(index).size;
}

void UISplitter::setPaneSize(int index, int size)
{
    at(index).size = CORE_MAX(size, 0);
    layout();
}

void UISplitter::setMinimumSize(int index, int size)
{
    at(index).min = CORE_MAX(size, 0);
    layout();
}

void UISplitter::setMinimumSizes(int first, int second)
{
    at(0).min = CORE_MAX(first, 0);
    at(1).min = CORE_MAX(second, 0);
    layout();
}

void UISplitter::setStretchPane(int index)
{
    _stretch = index;
    layout();
}

int UISplitter::stretchPane() const
{
    return _stretch == STRETCH_LAST ? paneCount() - 1 : _stretch;
}

void UISplitter::setPaneShown(int index, bool shown)
{
    if (at(index).visible != shown) {
        at(index).visible = shown;
        layout();
    }
}

bool UISplitter::paneShown(int index) const
{
    return at(index).visible;
}

void UISplitter::setSolo(int index)
{
    if (_solo != index) {
        _solo = index;
        layout();
    }
}

UIWidget *UISplitter::bar(int index) const
{
    return index > 0 && index < paneCount() ? at(index).bar : NULL;
}

void UISplitter::setBarFocusable(bool focusable)
{
    int i;
    _barsFocusable = focusable;
    for (i = 1; i < paneCount(); i++) {
        at(i).bar->setFocusable(focusable);
    }
}

void UISplitter::setQuietBars(bool quiet)
{
    _quietBars = quiet;
    layout();
}

void UISplitter::setLinedBars(bool lined)
{
    _linedBars = lined;
    invalidate();
}

/* ---- Fitting ----------------------------------------------------------- */

bool UISplitter::visiblePane(int index) const
{
    return at(index).visible && (_solo < 0 || _solo == index);
}

int UISplitter::previousVisible(int index) const
{
    int i;
    for (i = index - 1; i >= 0; i--) {
        if (visiblePane(i)) {
            return i;
        }
    }
    return -1;
}

int UISplitter::length() const
{
    return _orientation == UI_HORIZONTAL ? rect().w : rect().h;
}

int UISplitter::thickness() const
{
    const UILook *l = look();
    return l ? l->splitterThickness(_quietBars) : 1;
}

/* Takes up to `need` units from the visible panes other than `except`
 * that are above their minimum: the stretch pane first, then the last
 * ones backwards. */
void UISplitter::takeRoom(int need, int except)
{
    int order = paneCount() + 1, stretch = stretchPane(), k;
    for (k = 0; k < order && need > 0; k++) {
        int i = k == 0 ? stretch : paneCount() - k;
        int give;
        if (i < 0 || i >= paneCount() || i == except || (k > 0 && i == stretch) ||
            !visiblePane(i)) {
            continue;
        }
        give = CORE_MIN(CORE_MAX(at(i).shown - at(i).min, 0), need);
        at(i).shown -= give;
        need -= give;
    }
}

bool UISplitter::fit()
{
    int i, count = 0, sum = 0, avail, last = -1, stretch = stretchPane(), given = 0;
    bool stretchShown;

    for (i = 0; i < paneCount(); i++) {
        if (visiblePane(i)) {
            count++;
            sum += at(i).size;
            last = i;
        }
    }
    if (count == 0 || length() <= 0) {
        return false;
    }
    avail = CORE_MAX(length() - (count - 1) * thickness(), 0);
    stretchShown = stretch >= 0 && stretch < paneCount() && visiblePane(stretch);
    for (i = 0; i < paneCount(); i++) {
        Pane &p = at(i);
        if (!visiblePane(i)) {
            continue;
        }
        if (stretchShown) {
            p.shown = p.size + (i == stretch ? avail - sum : 0);
        } else if (i == last) {
            p.shown = avail - given;
        } else {
            p.shown = sum > 0 ? (int)((int64_t)p.size * avail / sum) : avail / count;
            given += p.shown;
        }
    }
    for (i = 0; i < paneCount(); i++) {
        if (visiblePane(i) && at(i).shown < at(i).min) {
            int need = at(i).min - at(i).shown;
            at(i).shown = at(i).min;
            takeRoom(need, i);
        }
    }
    return true;
}

void UISplitter::convertUnits(const UIStyleChange &change)
{
    bool across = _orientation == UI_HORIZONTAL;   /* panes side by side */
    int i;
    UIWidget::convertUnits(change);
    for (i = 0; i < (int)_panes.count; i++) {
        Pane &p = at(i);
        p.size = across ? change.units.x(p.size) : change.units.y(p.size);
        p.shown = across ? change.units.x(p.shown) : change.units.y(p.shown);
        p.min = across ? change.units.x(p.min) : change.units.y(p.min);
    }
}

void UISplitter::layout()
{
    bool across = _orientation == UI_HORIZONTAL;
    int pos = 0, len = length(), bar = thickness(), i;

    fit();
    for (i = 0; i < paneCount(); i++) {
        Pane &p = at(i);
        bool shown = visiblePane(i);
        bool barShown = shown && previousVisible(i) >= 0;
        int w;
        if (p.bar) {
            p.bar->setVisible(barShown);
        }
        p.widget->setVisible(shown);
        if (!shown) {
            continue;
        }
        if (barShown) {
            p.bar->setRect(across ? UIRect(pos, 0, bar, rect().h) : UIRect(0, pos, rect().w, bar));
            pos += bar;
        }
        w = CORE_MAX(CORE_MIN(p.shown, len - pos), 0);
        p.widget->setRect(across ? UIRect(pos, 0, w, rect().h) : UIRect(0, pos, rect().w, w));
        pos += p.shown;
    }
}

/* ---- Moving the bars --------------------------------------------------- */

int UISplitter::growPane(int index, int delta)
{
    int grown = 0, distance, i;
    if (delta <= 0 || !visiblePane(index) || !fit()) {
        return 0;
    }
    for (i = 0; i < paneCount(); i++) {   /* what shows becomes what is given */
        if (visiblePane(i)) {
            at(i).size = at(i).shown;
        }
    }
    /* the stretch pane, then by distance: before and after */
    for (distance = -1; distance < paneCount() && grown < delta; distance++) {
        int sides = distance < 0 ? 1 : 2, k;
        for (k = 0; k < sides && grown < delta; k++) {
            int j = distance < 0 ? stretchPane() : (k == 0 ? index - distance - 1
                                                          : index + distance + 1);
            int take;
            if (j < 0 || j >= paneCount() || j == index || !visiblePane(j) ||
                (distance >= 0 && j == stretchPane())) {
                continue;
            }
            take = CORE_MIN(delta - grown, CORE_MAX(at(j).size - at(j).min, 0));
            at(j).size -= take;
            grown += take;
        }
    }
    if (grown > 0) {
        at(index).size += grown;
        layout();
        notify(UI_NOTIFY_CHANGED);
    }
    return grown;
}

int UISplitter::moveBar(int index, int delta)
{
    int a = previousVisible(index), lo, hi, i;
    Pane *pa, *pb;

    if (a < 0 || !visiblePane(index) || !fit()) {
        return 0;
    }
    pa = &at(a);
    pb = &at(index);
    lo = CORE_MIN(-(pa->shown - pa->min), 0);
    hi = CORE_MAX(pb->shown - pb->min, 0);
    delta = CORE_CLAMP(delta, lo, hi);
    if (delta == 0) {
        return 0;
    }
    /* What shows becomes what is given: the user arranged it so. */
    for (i = 0; i < paneCount(); i++) {
        if (visiblePane(i)) {
            at(i).size = at(i).shown;
        }
    }
    pa->size += delta;
    pb->size -= delta;
    layout();
    notify(UI_NOTIFY_CHANGED);
    return delta;
}
