/*
 * ui/dock/UIDocumentTabs.cpp - Documents as tabs (see the header).
 */
#include "ui/dock/UIDocumentTabs.h"

#include "ui/UILook.h"
#include "ui/UIScreen.h"

UIDocumentTabsOwner::~UIDocumentTabsOwner()
{
}

void UIDocumentTabsOwner::documentShown(UIDocumentTabs *tabs, UIWidget *page)
{
    CORE_UNUSED(tabs);
    CORE_UNUSED(page);
}

void UIDocumentTabsOwner::documentChanged(UIDocumentTabs *tabs, UIWidget *page)
{
    CORE_UNUSED(tabs);
    CORE_UNUSED(page);
}

UIDocumentTabs::UIDocumentTabs()
    : _current(-1), _owner(NULL), _active(false), _pressedClose(-1), _pressedTab(-1),
      _dragging(false), _dragX(0), _grab(0)
{
    core_array_init(&_docs, sizeof(Doc));
}

UIDocumentTabs::~UIDocumentTabs()
{
    int i;
    for (i = 0; i < count(); i++) {
        delete doc(i).label;
        delete doc(i).title;
        delete doc(i).tooltip;
    }
    core_array_fini(&_docs);   /* the pages are children: deleted with the widget */
}

/* ---- Documents ---------------------------------------------------------- */

UIWidget *UIDocumentTabs::page(int index) const
{
    return doc(index).page;
}

int UIDocumentTabs::indexOf(const UIWidget *page) const
{
    int i;
    for (i = 0; i < count(); i++) {
        if (doc(i).page == page) {
            return i;
        }
    }
    return -1;
}

int UIDocumentTabs::indexContaining(const UIWidget *widget) const
{
    int i;
    for (i = 0; widget && i < count(); i++) {
        if (doc(i).page == widget || doc(i).page->isAncestorOf(widget)) {
            return i;
        }
    }
    return -1;
}

int UIDocumentTabs::addDocument(UIWidget *page, const char *title, bool focus)
{
    int  index = _current + 1;
    Doc  d;

    d.page = page;
    d.label = new UIString();
    d.title = new UIString(title ? title : "");
    d.tooltip = new UIString();
    d.modified = false;
    core_array_insert(&_docs, (size_t)index, &d);
    updateLabel(index);
    page->setVisible(false);
    addChild(page);
    if (_current >= index) {
        _current++;
    }
    setCurrent(index, focus);
    return index;
}

void UIDocumentTabs::updateLabel(int index)
{
    Doc       &d = doc(index);
    CoreStrBuf text;

    core_strbuf_init(&text);
    core_strbuf_append_cstr(&text, d.modified ? "*" : "");
    core_strbuf_append(&text, d.title->cStr(), d.title->length());
    d.label->set(core_strbuf_cstr(&text), text.len);
    core_strbuf_fini(&text);
}

void UIDocumentTabs::setTitle(int index, const char *title)
{
    doc(index).title->set(title ? title : "");
    updateLabel(index);
    keepCurrentShown();
    invalidate();
}

const UIString &UIDocumentTabs::title(int index) const
{
    return *doc(index).title;
}

void UIDocumentTabs::setModified(int index, bool modified)
{
    if (doc(index).modified != modified) {
        doc(index).modified = modified;
        updateLabel(index);
        keepCurrentShown();
        invalidate();
    }
}

bool UIDocumentTabs::modified(int index) const
{
    return doc(index).modified;
}

void UIDocumentTabs::setDocumentTooltip(int index, const char *text)
{
    doc(index).tooltip->set(text ? text : "");
}

void UIDocumentTabs::setCurrent(int index, bool focus)
{
    UIScreen *s = screen();
    UIWidget *shown;

    if (index < 0 || index >= count()) {
        return;
    }
    if (index != _current && _current >= 0 && _current < count()) {
        page(_current)->setVisible(false);
    }
    _current = index;
    shown = page(index);
    shown->setVisible(true);
    layout();
    keepCurrentShown();
    invalidate();
    if (focus && s && s->focus() != shown && !shown->isAncestorOf(s->focus()) &&
        !(shown->focusable() && s->setFocus(shown))) {
        s->focusFirstIn(shown);
    }
    if (_owner) {
        _owner->documentShown(this, shown);
    }
}

void UIDocumentTabs::remove(int index)
{
    UIWidget *gone = page(index);
    Doc       d = doc(index);

    core_array_remove(&_docs, (size_t)index);
    delete d.label;
    delete d.title;
    delete d.tooltip;
    removeChild(gone);
    delete gone;
    if (_pressedClose >= count()) {
        _pressedClose = -1;
    }
    _pressedTab = -1;   /* a drag ends with its tab */
    _dragging = false;
    if (count() == 0) {
        _current = -1;
        _strip.reset();
        invalidate();
        if (_owner) {
            _owner->documentShown(this, NULL);
        }
        return;
    }
    /* The tab to the left takes its place, as in IntelliJ. */
    if (index < _current || (index == _current && index > 0)) {
        _current--;
    }
    _current = CORE_MIN(_current, count() - 1);
    {
        int shown = _current;
        _current = -1;
        setCurrent(shown);
    }
}

void UIDocumentTabs::moveDocument(int from, int to)
{
    UIWidget *shown = currentPage();
    Doc       d = doc(from);
    if (from == to) {
        return;
    }
    core_array_remove(&_docs, (size_t)from);
    core_array_insert(&_docs, (size_t)to, &d);
    _current = shown ? indexOf(shown) : -1;
    keepCurrentShown();
    invalidate();
}

bool UIDocumentTabs::close(int index)
{
    if (index < 0 || index >= count()) {
        return false;
    }
    if (_owner && !_owner->documentCanClose(this, page(index))) {
        return false;
    }
    remove(indexOf(page(index)));
    return true;
}

/* ---- Geometry ------------------------------------------------------------ */

int *UIDocumentTabs::tabWidths(int *room) const
{
    const UILook *l = look();
    int *widths, i;
    if (!l) {
        return NULL;
    }
    widths = new int[count() > 0 ? count() : 1];
    for (i = 0; i < count(); i++) {
        widths[i] = l->documentTabWidth(*doc(i).label);
    }
    *room = l->documentStripRect(localRect()).w;
    return widths;
}

void UIDocumentTabs::keepCurrentShown()
{
    int room, *widths = tabWidths(&room);
    if (widths && _current >= 0) {
        _strip.keepShown(widths, count(), _current, room);
    }
    delete[] widths;
}

int UIDocumentTabs::tabAt(int x, int y, bool *onClose) const
{
    const UILook *l = look();
    int room, index, i, left;
    int *widths = tabWidths(&room);
    UIRect strip;

    *onClose = false;
    if (!widths) {
        return -1;
    }
    strip = l->documentStripRect(localRect());
    index = strip.contains(x, y) ? _strip.tabAt(widths, count(), room, x - strip.x) : -1;
    if (index >= 0) {
        for (left = strip.x, i = _strip.first(); i < index; i++) {
            left += widths[i];
        }
        *onClose = l->documentCloseRect(UIRect(left, strip.y, widths[index], strip.h))
                       .contains(x, y);
    }
    delete[] widths;
    return index;
}

int UIDocumentTabs::hiddenTabAt(int x, int y) const
{
    int room, index = -1;
    int *widths = tabWidths(&room);
    UIRect strip;
    if (widths) {
        strip = look()->documentStripRect(localRect());
        if (y >= strip.y && y < strip.bottom() && x >= localRect().x && x < localRect().right()) {
            index = _strip.hiddenAt(widths, count(), room, x - strip.x);
        }
    }
    delete[] widths;
    return index;
}

int UIDocumentTabs::tabX(int index) const
{
    int room, *widths = tabWidths(&room), x = -1, i, left;
    if (widths && index >= _strip.first() && index <= _strip.lastShown(widths, count(), room)) {
        left = look()->documentStripRect(localRect()).x;
        for (i = _strip.first(); i < index; i++) {
            left += widths[i];
        }
        x = left;
    }
    delete[] widths;
    return x;
}

int UIDocumentTabs::insertionAt(int x, int *gapX) const
{
    int room, *widths = tabWidths(&room), at = count(), last, tx, i;
    if (!widths) {
        *gapX = 0;
        return at;
    }
    tx = look()->documentStripRect(localRect()).x;
    last = _strip.lastShown(widths, count(), room);
    at = last + 1;
    for (i = _strip.first(); i <= last; i++) {
        if (x < tx + widths[i] / 2) {
            at = i;
            break;
        }
        tx += widths[i];
    }
    *gapX = tx;
    delete[] widths;
    return at;
}

UIRect UIDocumentTabs::pageRect() const
{
    const UILook *l = look();
    return l ? l->documentPageRect(localRect()) : localRect();
}

void UIDocumentTabs::layout()
{
    if (_current >= 0) {
        page(_current)->setRect(pageRect());
    }
    keepCurrentShown();
}

bool UIDocumentTabs::expanding(UIOrientation o) const
{
    CORE_UNUSED(o);
    return true;
}

/* ---- Painting and events ------------------------------------------------- */

void UIDocumentTabs::paint(UIPaintContext &ctx)
{
    int room, first = _strip.first(), last, n, i;
    int *widths = tabWidths(&room);
    const UIString **titles;
    UIDocumentTabsView v;

    if (count() == 0) {
        ctx.look->paintNoDocuments(ctx, localRect());
        delete[] widths;
        return;
    }
    last = widths && count() > 0 ? _strip.lastShown(widths, count(), room) : -1;
    n = count() > 0 ? last - first + 1 : 0;
    titles = new const UIString *[n > 0 ? n : 1];
    for (i = 0; i < n; i++) {
        titles[i] = doc(first + i).label;
    }
    v.titles = titles;
    v.count = n;
    v.current = _current >= first && _current <= last ? _current - first : -1;
    v.moreBefore = first > 0;
    v.moreAfter = last < count() - 1;
    v.active = _active;
    v.pressedClose = _pressedClose >= first && _pressedClose <= last ? _pressedClose - first
                                                                      : -1;
    v.enabled = effectivelyEnabled();
    ctx.look->paintDocumentTabs(ctx, localRect(), v);
    if (_dragging) {   /* where it goes, and the tab at the pointer, along the row */
        UIRect strip = ctx.look->documentStripRect(localRect());
        const UIString &label = *doc(_pressedTab).label;
        int gap, w = ctx.look->dockDragTabSize(label).w;
        int x = CORE_MAX(strip.x, CORE_MIN(_dragX - _grab, strip.right() - w));
        insertionAt(_dragX, &gap);
        ctx.look->paintDockDrop(ctx, UIRect(CORE_MIN(gap, strip.right() - 1), strip.y, 1,
                                            strip.h));
        ctx.look->paintDockDragTab(ctx, UIRect(x, strip.y, w, strip.h), label);
    }
    delete[] titles;
    delete[] widths;
}

void UIDocumentTabs::endDrag(bool drop)
{
    int from = _pressedTab, gap, to = insertionAt(_dragX, &gap);
    bool was = _dragging;
    _pressedTab = -1;
    _dragging = false;
    if (was) {
        invalidate();
        if (drop && from >= 0 && to != from && to != from + 1) {
            moveDocument(from, to > from ? to - 1 : to);
        }
    }
}

bool UIDocumentTabs::onKey(const UIKeyEvent &e)
{
    if (_dragging && e.scancode == PLAT_SCANCODE_ESCAPE) {
        endDrag(false);
        return true;
    }
    return false;
}

bool UIDocumentTabs::onMouse(const UIMouseEvent &e)
{
    bool onClose = false;
    int  index = tabAt(e.x, e.y, &onClose);

    switch (e.kind) {
    case UI_MOUSE_DOWN:
        if (index < 0 && e.button == PLAT_MOUSE_LEFT && hiddenTabAt(e.x, e.y) >= 0) {
            setCurrent(hiddenTabAt(e.x, e.y));   /* a mark of hidden tabs */
            return true;
        }
        if (index < 0) {
            return false;
        }
        if (e.button == PLAT_MOUSE_MIDDLE) {
            close(index);
        } else if (e.button == PLAT_MOUSE_LEFT && onClose) {
            _pressedClose = index;
            invalidate();
        } else if (e.button == PLAT_MOUSE_LEFT) {
            setCurrent(index);
            _pressedTab = index;
            _pressPoint = UIPoint(e.x, e.y);
            _grab = e.x - tabX(index);
        }
        return true;
    case UI_MOUSE_MOVE:
        if (_pressedTab >= 0 && look()) {
            UISize t = look()->dockDragThreshold();
            int dx = e.x - _pressPoint.x;
            _dragging = _dragging || dx >= t.w || -dx >= t.w;
            _dragX = e.x;
            if (_dragging) {
                invalidate();
            }
            return true;
        }
        return false;
    case UI_MOUSE_UP:
        if (_pressedTab >= 0) {
            _dragX = e.x;
            endDrag(true);
            return true;
        }
        if (_pressedClose >= 0) {
            int pressed = _pressedClose;
            _pressedClose = -1;
            invalidate();
            if (index == pressed && onClose) {
                close(pressed);
            }
            return true;
        }
        return false;
    default:
        return false;
    }
}

void UIDocumentTabs::onFocusWithinChanged(bool inside)
{
    UIScreen *s = screen();
    if (!inside && s && !s->activationLeft(this)) {
        return;   /* the focus is in a menu or nowhere: still active */
    }
    if (_active != inside) {
        _active = inside;
        invalidate();
    }
}

bool UIDocumentTabs::tooltipAt(int x, int y, UIString *out, UIRect *area) const
{
    bool onClose;
    int  index = tabAt(x, y, &onClose);
    if (index < 0 || doc(index).tooltip->empty()) {
        return false;
    }
    *out = *doc(index).tooltip;
    *area = look()->documentStripRect(localRect());
    return true;
}

bool UIDocumentTabs::onNotify(const UINotification &n)
{
    int index = indexContaining(n.source);
    if (n.kind != UI_NOTIFY_CHANGED || index < 0) {
        return false;
    }
    if (_owner) {
        _owner->documentChanged(this, page(index));
    }
    return true;
}

void UIDocumentTabs::cycle(int dir)
{
    if (count() > 1) {
        setCurrent((_current + dir + count()) % count());
    }
}

bool UIDocumentTabs::focusCommandState(UICommandId id, bool *enabled) const
{
    if (id == UI_COMMAND_DOCUMENT_CLOSE) {
        *enabled = _current >= 0;
        return true;
    }
    if (id == UI_COMMAND_DOCUMENT_NEXT || id == UI_COMMAND_DOCUMENT_PREVIOUS) {
        *enabled = count() > 1;
        return true;
    }
    return false;
}

void UIDocumentTabs::runFocusCommand(UICommandId id)
{
    if (id == UI_COMMAND_DOCUMENT_CLOSE) {
        close(_current);
    } else {
        cycle(id == UI_COMMAND_DOCUMENT_NEXT ? 1 : -1);
    }
}
