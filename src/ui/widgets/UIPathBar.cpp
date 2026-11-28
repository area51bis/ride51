#include "ui/widgets/UIPathBar.h"

#include "core/path.h"

#include <string.h>

UIPathBar::UIPathBar() : _hot(-1), _cursor(0), _pressed(-1), _chosen(-1)
{
    core_array_init(&_ends, sizeof(size_t));
    setFocusable(true);
}

UIPathBar::~UIPathBar()
{
    core_array_fini(&_ends);
}

void UIPathBar::setPath(const char *path)
{
    const char *p = path;
    size_t i = 0, len = strlen(path), end;

    _path.set(path);
    _segments.clear();
    core_array_clear(&_ends);
    /* The root: everything up to the first separator, included. */
    while (i < len && !core_path_is_separator(p[i])) {
        i++;
    }
    end = i < len ? i + 1 : len;
    {
        UIString root(p, end);
        _segments.add(root.cStr());
        core_array_append(&_ends, &end);
    }
    i = end;
    while (i < len) {
        size_t start = i;
        while (i < len && !core_path_is_separator(p[i])) {
            i++;
        }
        if (i > start) {
            UIString part(p + start, i - start);
            _segments.add(part.cStr());
            core_array_append(&_ends, &i);
        }
        i++;
    }
    _cursor = _segments.count() - 1;
    _hot = -1;
    _pressed = -1;
    invalidate();
}

void UIPathBar::segmentPath(int i, UIString *out) const
{
    out->set(_path.cStr(), *CORE_ARRAY_AT(&_ends, size_t, (size_t)i));
}

int UIPathBar::layoutSegments(UIPathSegmentView **out, int *count, bool *elided) const
{
    const UILook *l = look();
    int n = _segments.count(), first, i, x, total;
    int sep = l ? l->pathSeparatorWidth() : 1;

    *out = new UIPathSegmentView[n > 0 ? n : 1];
    *count = 0;
    *elided = false;
    if (!l || n == 0) {
        return 0;
    }
    /* Show the tail that fits: drop leading parts behind the mark. */
    for (first = 0; first < n - 1; first++) {
        total = first > 0 ? l->pathElisionWidth() : 0;
        for (i = first; i < n; i++) {
            const UIString &s = _segments.at(i);
            total += l->pathSegmentWidth(s.cStr(), s.length()) + (i > 0 && i < n - 1 ? sep : 0);
        }
        if (total <= rect().w) {
            break;
        }
    }
    *elided = first > 0;
    x = *elided ? l->pathElisionWidth() : 0;
    for (i = first; i < n; i++) {
        const UIString &s = _segments.at(i);
        UIPathSegmentView &v = (*out)[*count];
        v.text = s.cStr();
        v.len = s.length();
        v.x = x;
        v.w = l->pathSegmentWidth(s.cStr(), s.length());
        v.separatorAfter = i > 0 && i < n - 1;
        x += v.w + (v.separatorAfter ? sep : 0);
        (*count)++;
    }
    return first;
}

int UIPathBar::segmentAt(int x) const
{
    UIPathSegmentView *v;
    int count, first, i, found = -1;
    bool elided;
    first = layoutSegments(&v, &count, &elided);
    for (i = 0; i < count; i++) {
        if (x >= v[i].x && x < v[i].x + v[i].w) {
            found = first + i;
        }
    }
    delete[] v;
    return found;
}

void UIPathBar::paint(UIPaintContext &ctx)
{
    UIPathSegmentView *v;
    UIPathBarView view;
    int count, first, hot;
    bool elided;

    first = layoutSegments(&v, &count, &elided);
    hot = _pressed >= 0 ? _pressed : _hot >= 0 ? _hot : hasFocus() ? _cursor : -1;
    view.segments = v;
    view.count = count;
    view.elided = elided;
    view.hot = hot >= first ? hot - first : -1;
    view.state = UILook::controlState(*this, _pressed >= 0);
    ctx.look->paintPathBar(ctx, localRect(), view);
    delete[] v;
}

void UIPathBar::choose(int i)
{
    if (i >= 0 && i < segmentCount()) {
        _chosen = i;
        notify(UI_NOTIFY_ACTIVATED);
    }
}

bool UIPathBar::onKey(const UIKeyEvent &e)
{
    int last = segmentCount() - 1, to = _cursor;
    if (e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT)) {
        return false;
    }
    switch (e.scancode) {
    case PLAT_SCANCODE_LEFT:
        to = CORE_MAX(_cursor - 1, 0);
        break;
    case PLAT_SCANCODE_RIGHT:
        to = CORE_MIN(_cursor + 1, last);
        break;
    case PLAT_SCANCODE_HOME:
        to = 0;
        break;
    case PLAT_SCANCODE_END:
        to = last;
        break;
    case PLAT_SCANCODE_RETURN:
    case PLAT_SCANCODE_KP_ENTER:
    case PLAT_SCANCODE_SPACE:
        choose(_cursor);
        return true;
    default:
        return false;
    }
    if (to != _cursor) {
        _cursor = to;
        invalidate();
    }
    return true;
}

bool UIPathBar::onMouse(const UIMouseEvent &e)
{
    int i = localRect().contains(e.x, e.y) ? segmentAt(e.x) : -1;
    switch (e.kind) {
    case UI_MOUSE_ENTER:
    case UI_MOUSE_MOVE:
        if (i != _hot) {
            _hot = i;
            invalidate();
        }
        return _pressed >= 0;
    case UI_MOUSE_LEAVE:
        _hot = -1;
        invalidate();
        return false;
    case UI_MOUSE_DOWN:
        if (e.button != PLAT_MOUSE_LEFT || i < 0) {
            return false;
        }
        _pressed = i;
        _cursor = i;
        invalidate();
        return true;
    case UI_MOUSE_UP: {
        int was = _pressed;
        if (was < 0) {
            return false;
        }
        _pressed = -1;
        invalidate();
        if (i == was) {
            choose(i);
        }
        return true;
    }
    default:
        return false;
    }
}

void UIPathBar::onFocusChanged(bool focused)
{
    if (focused) {
        _cursor = segmentCount() - 1;
    }
    UIWidget::onFocusChanged(focused);
}

UISize UIPathBar::minimumSize() const
{
    const UILook *l = look();
    UISize want = preferredSize();
    if (!l) {
        return want;
    }
    return UISize(CORE_MIN(l->outerSize(&UILook::textInputTextRect,
                                        UISize(8 * l->charWidth(), 0)).w, want.w),
                  want.h);
}

UISize UIPathBar::preferredSize() const
{
    const UILook *l = look();
    if (!l) {
        return size();
    }
    return UISize(l->outerSize(&UILook::textInputTextRect,
                               UISize(textSize(UISize(40, 1)).w * l->charWidth(), 0)).w,
                  l->fieldHeight());
}
