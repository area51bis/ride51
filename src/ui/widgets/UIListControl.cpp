#include "ui/widgets/UIListControl.h"

UIListControl::UIListControl()
    : _selected(-1), _dragging(false), _framed(false), _reveal(false), _barWhenNeeded(false),
      _barShown(true), _bar(new UIScrollBar(UI_VERTICAL)),
      _scroll(this, this)
{
    setFocusable(true);
    _bar->setBackground(UI_ROLE_LIST_BG);
    addChild(_bar);
}

UIListControl::~UIListControl()
{
}

/* ---- Geometry and scrolling -------------------------------------------- */

/* Inside the frame, if any: the rows, and the bar at their right. */
static UIRect innerRect(const UILook *l, const UIRect &local, bool framed)
{
    return l && framed ? l->listClientRect(local) : local;
}

UIRect UIListControl::rowsRect() const
{
    const UILook *l = look();
    int bar = !_barShown ? 0 : l ? l->scrollBarThickness() : 1;
    UIRect in = innerRect(l, localRect(), _framed);
    return UIRect(in.x, in.y, CORE_MAX(in.w - bar, 0), in.h);
}

void UIListControl::setScrollBarsWhenNeeded(bool whenNeeded)
{
    _barWhenNeeded = whenNeeded;
    syncBar();
}

void UIListControl::setFramed(bool framed)
{
    if (framed != _framed) {
        _framed = framed;
        layout();
        invalidate();
    }
}

int UIListControl::rowHeight() const
{
    const UILook *l = look();
    return l ? l->lineHeight() : 1;
}

int UIListControl::visibleRows() const
{
    return CORE_MAX(rowsRect().h / rowHeight(), 1);
}

int UIListControl::topItem() const
{
    return _scroll.position() / rowHeight();
}

int UIListControl::itemAt(int x, int y) const
{
    int row;
    if (!rowsRect().contains(x, y)) {
        return -1;
    }
    row = rowAt(y);
    return row < rowCount() ? row : -1;
}

int UIListControl::rowAt(int y) const
{
    return (y - rowsRect().y + _scroll.position()) / rowHeight();
}

/* The content is the rows; the bar shows the position in units, at the
 * rows' right (only while they do not fit, if so asked). */
void UIListControl::syncBar()
{
    const UILook *l = look();
    int bar = l ? l->scrollBarThickness() : 1;
    UIRect in = innerRect(l, localRect(), _framed);
    int view, h = rowHeight();
    bool shown = !_barWhenNeeded || rowCount() * h > in.h;
    if (shown != _barShown) {
        _barShown = shown;
        _bar->setVisible(shown);
        invalidate();
    }
    _bar->setRect(UIRect(in.right() - bar, in.y, bar, in.h));
    view = rowsRect().h;
    _scroll.setMaximum(rowCount() * h - view);
    _bar->setRange(0, _scroll.maximum(), CORE_MAX(view, 1));
    _bar->setStep(h);
    _bar->setValue(_scroll.position());
}

void UIListControl::scrollerMoved(UIScroller &scroller)
{
    _bar->setValue(scroller.position());
    invalidate();
}

/* Brings the selected row into view, from where the view is going (keys
 * repeat). Without a look or a size there is nothing to measure the view
 * with: it is done once laid out. */
void UIListControl::reveal(bool smooth)
{
    int h = rowHeight(), view = rowsRect().h, at = _scroll.target(), to = at;
    _reveal = !look() || view <= 0;
    if (_reveal) {
        return;
    }
    if (_selected * h < at) {
        to = _selected * h;
    } else if ((_selected + 1) * h > at + view) {
        to = (_selected + 1) * h - view;
    }
    if (smooth) {
        _scroll.glideTo(to);
    } else {
        _scroll.jumpTo(to);
    }
}

void UIListControl::setTopItem(int row)
{
    _scroll.jumpTo(row * rowHeight());
}

void UIListControl::convertUnits(const UIStyleChange &change)
{
    int max = change.units.y(_scroll.maximum()), pos = change.units.y(_scroll.position());
    UIWidget::convertUnits(change);
    _scroll.setMaximum(max);
    _scroll.jumpTo(pos);
}

void UIListControl::setSelected(int row)
{
    if (row < -1 || row >= rowCount()) {
        return;
    }
    if (row != _selected) {
        _selected = row;
        invalidate();
    }
    if (row >= 0) {
        reveal(true);
    }
}

void UIListControl::rowsChanged(int selected)
{
    _selected = CORE_CLAMP(selected, -1, rowCount() - 1);
    syncBar();   /* re-clamps to the new count */
    setSelected(_selected);
    invalidate();
}

void UIListControl::choose(int row)
{
    int old = _selected;
    if (rowCount() == 0) {
        return;
    }
    setSelected(CORE_CLAMP(row, 0, rowCount() - 1));
    if (_selected != old) {
        notify(UI_NOTIFY_CHANGED);
    }
}

void UIListControl::layout()
{
    syncBar();   /* places the bar, re-clamps to the new height */
    if (_reveal && _selected >= 0) {
        reveal(false);   /* shown already there, not sliding */
    }
}

/* ---- Painting ---------------------------------------------------------- */

/* The rows inside their own frame, so one shown in part at either edge
 * is cut there; the empty part below the last one. */
void UIListControl::paint(UIPaintContext &ctx)
{
    UIRect rows = rowsRect();
    int h = ctx.look->lineHeight(), pos = _scroll.position(), i = pos / h, y = i * h - pos;

    ctx.painter->pushFrame(rows);
    for (; i < rowCount() && y < rows.h; i++, y += h) {
        paintRow(ctx, UIRect(0, y, rows.w, h), i);
    }
    if (y < rows.h) {
        ctx.look->paintListEmpty(ctx, UIRect(0, y, rows.w, rows.h - y), effectivelyEnabled());
    }
    ctx.painter->popFrame();
    if (_framed) {
        ctx.look->paintListFrame(ctx, localRect(), UILook::controlState(*this, false));
    }
}

/* ---- Events ------------------------------------------------------------ */

bool UIListControl::activateRow(int row)
{
    CORE_UNUSED(row);
    return notify(UI_NOTIFY_ACTIVATED);
}

bool UIListControl::pressRow(int row, int x, int clicks)
{
    CORE_UNUSED(row);
    CORE_UNUSED(x);
    CORE_UNUSED(clicks);
    return false;
}

bool UIListControl::onNotify(const UINotification &n)
{
    if (n.source == _bar && n.kind == UI_NOTIFY_CHANGED) {
        _scroll.jumpTo(_bar->value());
        return true;
    }
    return false;
}

bool UIListControl::onKey(const UIKeyEvent &e)
{
    int page = visibleRows();
    if (e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT)) {
        return false;
    }
    switch (e.scancode) {
    case PLAT_SCANCODE_UP:
        choose(_selected - 1);
        return true;
    case PLAT_SCANCODE_DOWN:
        choose(_selected + 1);
        return true;
    case PLAT_SCANCODE_PAGEUP:
        choose(_selected - (page - 1));
        return true;
    case PLAT_SCANCODE_PAGEDOWN:
        choose(_selected < 0 ? page - 1 : _selected + (page - 1));
        return true;
    case PLAT_SCANCODE_HOME:
        choose(0);
        return true;
    case PLAT_SCANCODE_END:
        choose(rowCount() - 1);
        return true;
    case PLAT_SCANCODE_RETURN:
    case PLAT_SCANCODE_KP_ENTER:
        return _selected >= 0 && activateRow(_selected);
    default:
        return false;
    }
}

const UIString &UIListControl::textOf(int row, const void *self)
{
    return static_cast<const UIListControl *>(self)->rowText(row);
}

bool UIListControl::onText(uint32_t codepoint, uint32_t modifiers)
{
    int k;

    if ((modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT)) || codepoint < 0x20) {
        return false;
    }
    /* Next row after the selection whose first character matches. */
    k = UIStringList::findByInitial(rowCount(), textOf, this, UIHotkeyLabel::fold(codepoint),
                                     _selected);
    if (k >= 0) {
        choose(k);
    }
    return true;   /* letters never leave a list (they would hit hotkeys) */
}

bool UIListControl::onMouse(const UIMouseEvent &e)
{
    switch (e.kind) {
    case UI_MOUSE_DOWN: {
        int row = rowAt(e.y);
        if (!rowsRect().contains(e.x, e.y)) {
            return false;
        }
        if (e.button == PLAT_MOUSE_RIGHT) {
            /* The row clicked is chosen and the context menu (the screen
             * opens it, not consumed) acts on it, as in every IDE. */
            if (row < rowCount()) {
                choose(row);
            }
            return false;
        }
        if (e.button != PLAT_MOUSE_LEFT) {
            return false;
        }
        if (row < rowCount()) {
            choose(row);
            if (pressRow(row, e.x - rowsRect().x, e.clicks)) {
                return true;
            }
            if (e.clicks == 2) {
                activateRow(row);
                return true;
            }
        }
        _dragging = true;
        return true;
    }
    case UI_MOUSE_MOVE:
        if (_dragging) {
            /* Dragging above or below the rows scrolls one row per move. */
            UIRect rows = rowsRect();
            choose(e.y < rows.y        ? _selected - 1
                   : e.y >= rows.bottom() ? _selected + 1
                                         : rowAt(e.y));
        }
        return _dragging;
    case UI_MOUSE_UP: {
        bool was = _dragging;
        _dragging = false;
        return was;
    }
    case UI_MOUSE_WHEEL:
        _scroll.glideBy(UIScrollBar::wheelDelta(e.wheelDy) * rowHeight());
        return true;
    default:
        return false;
    }
}

UISize UIListControl::preferredSize() const
{
    const UILook *l = look();
    UISize text = textSize(UISize(20, 5)), rows;
    if (!l) {
        return size();
    }
    rows = UISize(text.w * l->charWidth() + l->scrollBarThickness(), text.h * l->lineHeight());
    return _framed ? l->outerSize(&UILook::listClientRect, rows) : rows;
}

/* A few rows of a few characters. */
UISize UIListControl::minimumSize() const
{
    const UILook *l = look();
    UISize want = preferredSize(), rows;
    if (!l) {
        return want;
    }
    rows = UISize(MIN_CHARS * l->charWidth() + l->scrollBarThickness(),
                  MIN_ROWS * l->lineHeight());
    rows = _framed ? l->outerSize(&UILook::listClientRect, rows) : rows;
    return UISize(CORE_MIN(rows.w, want.w), CORE_MIN(rows.h, want.h));
}

bool UIListControl::expanding(UIOrientation o) const
{
    CORE_UNUSED(o);
    return true;
}
