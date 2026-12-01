#include "ui/dock/UIDockDrag.h"

UIDockDrag::UIDockDrag(UIDockArea *area) : _area(area), _panel(NULL), _floating(false)
{
}

bool UIDockDrag::begin(UIDockPanel *panel)
{
    if (_panel || _area->_maximized || !panel->group() ||
        panel->group()->placement() == UIDockGroup::WINDOW) {
        return false;   /* a panel in a window goes back by its menu */
    }
    _panel = panel;
    _floating = panel->group()->floating();
    return true;
}

static UIDockDrop nowhere()
{
    UIDockDrop d;
    d.kind = UIDockDrop::NONE;
    d.node = NULL;
    d.side = UI_DOCK_CENTER;
    d.index = -1;
    return d;
}

/* The outer quarter of `r` nearest to `p`, or UI_DOCK_CENTER. */
static UIDockSide zoneIn(const UIRect &r, UIPoint p)
{
    struct Edge {
        UIDockSide side;
        int        distance;
        int        size;
    };
    const Edge edges[] = {
        { UI_DOCK_LEFT, p.x - r.x, r.w },
        { UI_DOCK_RIGHT, r.right() - 1 - p.x, r.w },
        { UI_DOCK_TOP, p.y - r.y, r.h },
        { UI_DOCK_BOTTOM, r.bottom() - 1 - p.y, r.h },
    };
    UIDockSide best = UI_DOCK_CENTER;
    int64_t bestDistance = 0, bestSize = 1;
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(edges); i++) {
        const Edge &e = edges[i];
        /* Nearest relative to the size: d / size < bestD / bestSize. */
        if (e.distance * 4 < e.size &&
            (best == UI_DOCK_CENTER || (int64_t)e.distance * bestSize < bestDistance * e.size)) {
            best = e.side;
            bestDistance = e.distance;
            bestSize = e.size;
        }
    }
    return best;
}

/* The part of `r` on `side`, `size` units thick. */
static UIRect sidePart(const UIRect &r, UIDockSide side, int size)
{
    switch (side) {
    case UI_DOCK_LEFT:
        return UIRect(r.x, r.y, CORE_MIN(size, r.w), r.h);
    case UI_DOCK_RIGHT:
        return UIRect(r.right() - CORE_MIN(size, r.w), r.y, CORE_MIN(size, r.w), r.h);
    case UI_DOCK_TOP:
        return UIRect(r.x, r.y, r.w, CORE_MIN(size, r.h));
    case UI_DOCK_BOTTOM:
        return UIRect(r.x, r.bottom() - CORE_MIN(size, r.h), r.w, CORE_MIN(size, r.h));
    case UI_DOCK_CENTER:
        break;
    }
    return r;
}

/* The side of the band along an edge of `r` that holds `p`, or CENTER. */
static UIDockSide edgeBand(const UIRect &r, UIPoint p, int band)
{
    const UIDockSide sides[] = { UI_DOCK_LEFT, UI_DOCK_RIGHT, UI_DOCK_TOP, UI_DOCK_BOTTOM };
    const bool in[] = { p.x < r.x + band, p.x >= r.right() - band, p.y < r.y + band,
                        p.y >= r.bottom() - band };
    size_t k;
    if (!r.contains(p.x, p.y)) {
        return UI_DOCK_CENTER;
    }
    for (k = 0; k < CORE_ARRAY_COUNT(sides); k++) {
        if (in[k]) {
            return sides[k];
        }
    }
    return UI_DOCK_CENTER;
}

UIDockNode *UIDockDrag::nodeAt(UIPoint p) const
{
    UIDockNode *node = _area->_root;
    while (node->kind() == UI_DOCK_SPLIT) {
        UIDockSplit *s = static_cast<UIDockSplit *>(node);
        UIDockNode *next = NULL;
        int i;
        for (i = 0; i < s->count() && !next; i++) {
            UIDockNode *c = s->child(i);
            next = c->visible() && _area->nodeRect(c).contains(p.x, p.y) ? c : NULL;
        }
        if (!next) {
            return NULL;   /* on a bar */
        }
        node = next;
    }
    return node;
}

/* Over a floating panel other than the one dragged: they are not places,
 * and what lies under them is hidden. */
bool UIDockDrag::overFloat(UIPoint p) const
{
    int i;
    for (i = 0; i < _area->floatCount(); i++) {
        UIDockGroup *g = _area->floatAt(i);
        if (g->visible() && g != _panel->group() && g->rect().contains(p.x, p.y)) {
            return true;
        }
    }
    return false;
}

UIDockDrop UIDockDrag::groupDrop(UIDockGroup *g, UIPoint p) const
{
    UIDockDrop d = nowhere();
    UIRect r = _area->nodeRect(g);
    UIRect strip = g->stripRect().translated(r.x, r.y);
    UIDockGroup *source = _panel->group();
    bool alone = g == source && g->panelCount() == 1;

    d.node = g;
    if (strip.contains(p.x, p.y)) {
        int gap, at = g->insertionAt(p.x - r.x, &gap), own = g->tabIndex(_panel);
        if (alone || (own >= 0 && (at == own || at == own + 1))) {
            return nowhere();   /* it would stay where it is */
        }
        d.kind = UIDockDrop::NODE;
        d.side = UI_DOCK_CENTER;
        d.index = at;
        d.rect = UIRect(r.x + gap, strip.y, 1, strip.h);
        return d;
    }
    d.side = zoneIn(r, p);
    if (alone || (g == source && d.side == UI_DOCK_CENTER)) {
        return nowhere();
    }
    d.kind = UIDockDrop::NODE;
    d.rect = d.side == UI_DOCK_CENTER
                 ? r
                 : sidePart(r, d.side, _area->extent(g, uiDockSideOrientation(d.side)) / 2);
    return d;
}

UIDockDrop UIDockDrag::treeDrop(UIPoint p, uint32_t modifiers) const
{
    const UILook *l = _area->look();
    UIRect tree = _area->localRect();
    UIDockDrop d = nowhere();
    UIDockNode *node;
    UIDockSide side;
    UIRect r;

    if (overFloat(p) || (_floating && (modifiers & PLAT_MOD_CTRL))) {
        return d;   /* a floating panel only moves */
    }
    node = nodeAt(p);
    if (node && node->kind() == UI_DOCK_GROUP) {   /* a row of tabs before the edge's band */
        UIDockGroup *g = static_cast<UIDockGroup *>(node);
        UIRect at = _area->nodeRect(g);
        if (g->stripRect().translated(at.x, at.y).contains(p.x, p.y)) {
            return groupDrop(g, p);
        }
    }
    side = edgeBand(tree, p, l ? l->dockEdgeZone() : 1);
    if (side != UI_DOCK_CENTER) {
        UIOrientation o = uiDockSideOrientation(side);
        d.kind = UIDockDrop::EDGE;
        d.side = side;
        d.rect = sidePart(tree, side, CORE_MIN(_area->defaultSize(o),
                                               _area->extent(_area->_root, o) / 3));
        return d;
    }
    if (!node) {
        return d;
    }
    if (node->kind() == UI_DOCK_GROUP) {
        return groupDrop(static_cast<UIDockGroup *>(node), p);
    }
    r = _area->nodeRect(node);
    d.node = node;
    d.side = zoneIn(r, p);
    if (d.side == UI_DOCK_CENTER) {
        UIDockGroup *g = _panel->group();
        UIRect now = g ? _area->nodeRect(g) : UIRect(0, 0, 1, 1);
        if (_floating) {
            return nowhere();   /* it just moves */
        }
        /* Float the panel there, as big as it is now. */
        d.kind = UIDockDrop::FLOAT;
        d.node = NULL;
        d.rect = UIRect(CORE_MIN(p.x, CORE_MAX(_area->rect().w - now.w, 0)),
                        CORE_MIN(p.y, CORE_MAX(_area->rect().h - now.h, 0)), now.w, now.h);
        return d;
    }
    {
        UIOrientation o = uiDockSideOrientation(d.side);
        d.kind = UIDockDrop::NODE;
        d.rect = sidePart(r, d.side, CORE_MIN(_area->defaultSize(o), _area->extent(node, o) / 2));
    }
    return d;
}

UIDockDrop UIDockDrag::dropAt(UIPoint local, uint32_t modifiers) const
{
    if (!_panel || !_area->localRect().contains(local.x, local.y)) {
        return nowhere();
    }
    return treeDrop(local, modifiers);
}

void UIDockDrag::moveTo(UIPoint local, uint32_t modifiers)
{
    UIDockDrop d = dropAt(local, modifiers);
    _area->showMark(d.kind == UIDockDrop::NONE ? NULL : &d.rect);
}

void UIDockDrag::perform(const UIDockDrop &d)
{
    switch (d.kind) {
    case UIDockDrop::EDGE:
        _area->dockAtEdge(_panel, d.side);
        return;
    case UIDockDrop::NODE:
        if (d.side == UI_DOCK_CENTER) {
            _area->moveToGroup(_panel, static_cast<UIDockGroup *>(d.node), d.index);
        } else {
            _area->dockBeside(_panel, d.node, d.side);
        }
        return;
    case UIDockDrop::FLOAT:
        _area->floatPanel(_panel, d.rect);
        return;
    case UIDockDrop::NONE:
        return;
    }
}

void UIDockDrag::finish(UIPoint local, uint32_t modifiers, bool drop)
{
    UIDockDrop d = dropAt(local, modifiers);
    UIDockPanel *p = _panel;
    _area->showMark(NULL);
    if (!p) {
        return;
    }
    if (drop) {
        perform(d);
    }
    _panel = NULL;
}
