#include "ui/widgets/UIGrid.h"

/* One axis measured: the lines shown, their sizes and shares of extra
 * room, then their positions. */
struct UIGrid::Measure {
    int   count;
    int  *size;
    int  *pos;
    int  *stretch;   /* effective share */
    bool *shown;
    int   total;     /* preferred length, gaps included */

    explicit Measure(int n)
        : count(n), size(new int[n + 1]), pos(new int[n + 1]), stretch(new int[n + 1]),
          shown(new bool[n + 1]), total(0)
    {
    }
    ~Measure()
    {
        delete[] size;
        delete[] pos;
        delete[] stretch;
        delete[] shown;
    }

private:
    Measure(const Measure &);
    Measure &operator=(const Measure &);
};

UIGrid::UIGrid(UISpacing gap) : _gap(gap)
{
    int o;
    core_array_init(&_cells, sizeof(Cell));
    for (o = 0; o < 2; o++) {
        _lines[o].count = 0;
        _lines[o].stretch = NULL;
        _lines[o].uniform = false;
    }
}

UIGrid::~UIGrid()
{
    core_array_fini(&_cells);
    delete[] _lines[UI_HORIZONTAL].stretch;
    delete[] _lines[UI_VERTICAL].stretch;
}

void UIGrid::growLines(UIOrientation o, int count)
{
    Lines &l = _lines[o];
    int *grown, i;
    if (count <= l.count) {
        return;
    }
    grown = new int[count];
    for (i = 0; i < count; i++) {
        grown[i] = i < l.count ? l.stretch[i] : -1;
    }
    delete[] l.stretch;
    l.stretch = grown;
    l.count = count;
}

UIWidget *UIGrid::add(UIWidget *w, int row, int column, int rowSpan, int columnSpan,
                      UIAlign hAlign, UIAlign vAlign)
{
    Cell *c;
    CORE_ASSERT(w && row >= 0 && column >= 0 && rowSpan > 0 && columnSpan > 0);
    c = static_cast<Cell *>(core_array_push(&_cells));
    c->w = w;
    c->start[UI_HORIZONTAL] = column;
    c->start[UI_VERTICAL] = row;
    c->span[UI_HORIZONTAL] = columnSpan;
    c->span[UI_VERTICAL] = rowSpan;
    c->align[UI_HORIZONTAL] = hAlign;
    c->align[UI_VERTICAL] = vAlign;
    growLines(UI_HORIZONTAL, column + columnSpan);
    growLines(UI_VERTICAL, row + rowSpan);
    addChild(w);
    layout();
    return w;
}

int UIGrid::addRow(UIWidget *label, UIWidget *field, UIWidget *after)
{
    int row = rowCount();
    add(label, row, 0);
    add(field, row, 1);
    if (after) {
        add(after, row, 2);
    }
    return row;
}

void UIGrid::setColumnStretch(int column, int stretch)
{
    growLines(UI_HORIZONTAL, column + 1);
    _lines[UI_HORIZONTAL].stretch[column] = stretch;
    layout();
}

void UIGrid::setRowStretch(int row, int stretch)
{
    growLines(UI_VERTICAL, row + 1);
    _lines[UI_VERTICAL].stretch[row] = stretch;
    layout();
}

void UIGrid::setUniform(UIOrientation o, bool uniform)
{
    _lines[o].uniform = uniform;
    layout();
}

int UIGrid::gapAlong(UIOrientation o) const
{
    const UILook *l = look();
    return l ? l->spacing(_gap).along(o) : 0;
}

/* Sizes from the visible widgets: a widget in one line sets its size; one
 * spanning several adds what they lack to the last of them that
 * stretches (or the last one). */
void UIGrid::measure(UIOrientation o, Measure *m, bool least) const
{
    const Lines &lines = _lines[o];
    bool *expands = new bool[m->count + 1], *holds = new bool[m->count + 1];
    int gap = gapAlong(o), largest = 0, shownCount = 0, pass, i;
    size_t k;

    for (i = 0; i < m->count; i++) {
        m->size[i] = 0;
        m->shown[i] = false;
        expands[i] = holds[i] = false;
    }
    for (pass = 0; pass < 2; pass++) {   /* single lines first, then spans */
        for (k = 0; k < _cells.count; k++) {
            const Cell &c = *CORE_ARRAY_AT(&_cells, Cell, k);
            int s = c.start[o], e = s + c.span[o] - 1, want, have, last;
            if (!c.w->visible() || (c.span[o] > 1) != (pass == 1)) {
                continue;
            }
            want = (least ? c.w->minimumSize() : c.w->preferredSize()).along(o);
            for (i = s; i <= e; i++) {
                m->shown[i] = holds[i] = true;
            }
            if (pass == 0) {
                m->size[s] = CORE_MAX(m->size[s], want);
                expands[s] = expands[s] || c.w->expanding(o);
                continue;
            }
            for (have = (c.span[o] - 1) * gap, last = e, i = s; i <= e; i++) {
                have += m->size[i];
                if (lines.stretch[i] > 0 || (lines.stretch[i] < 0 && expands[i])) {
                    last = i;
                }
            }
            m->size[last] += CORE_MAX(want - have, 0);
            expands[last] = expands[last] || c.w->expanding(o);
        }
    }
    for (i = 0; i < m->count; i++) {
        m->stretch[i] = lines.stretch[i] >= 0 ? lines.stretch[i] : (expands[i] ? 1 : 0);
        m->shown[i] = m->shown[i] || m->stretch[i] > 0;   /* a spring */
        if (holds[i]) {
            largest = CORE_MAX(largest, m->size[i]);
        }
    }
    m->total = 0;
    for (i = 0; i < m->count; i++) {
        if (lines.uniform && holds[i]) {
            m->size[i] = largest;
        }
        if (m->shown[i]) {
            m->total += m->size[i] + (shownCount++ > 0 ? gap : 0);
        }
    }
    delete[] expands;
    delete[] holds;
}

/* Fits the measured lines into `room`, then sets their positions. */
void UIGrid::share(UIOrientation o, int room, Measure *m, const Measure &least) const
{
    int extra = room - m->total, shares = 0, given = 0, last = -1, gap = gapAlong(o), x = 0, i;

    for (i = 0; i < m->count; i++) {
        if (m->shown[i] && m->stretch[i] > 0) {
            shares += m->stretch[i];
            last = i;
        }
    }
    if (extra > 0 && shares > 0) {
        for (i = 0; i < m->count; i++) {
            if (m->shown[i] && m->stretch[i] > 0) {
                int part = i == last ? extra - given : extra * m->stretch[i] / shares;
                m->size[i] += part;
                given += part;
            }
        }
    }
    /* Too little room: from the stretching lines, then from the last ones, down to their
     * least, then below it (cut) */
    for (int floor = 1; floor >= 0; floor--) {
        for (int stretching = 1; stretching >= 0; stretching--) {
            for (i = m->count - 1; extra < 0 && i >= 0; i--) {
                if (stretching && !(m->shown[i] && m->stretch[i] > 0)) {
                    continue;
                }
                int take = CORE_MIN(-extra, m->size[i] - (floor ? least.size[i] : 0));
                if (take > 0) {
                    m->size[i] -= take;
                    extra += take;
                }
            }
        }
    }
    for (i = 0; i < m->count; i++) {
        m->pos[i] = x;
        if (m->shown[i]) {
            x += m->size[i] + gap;
        }
    }
}

int UIGrid::placeInCell(UIAlign align, bool expands, UIOrientation o, int start, int cell,
                        int want, int *len) const
{
    if (align == UI_ALIGN_AUTO) {
        bool oneLine = o == UI_VERTICAL && want <= look()->fieldHeight();
        align = expands ? UI_ALIGN_FILL : oneLine ? UI_ALIGN_CENTER : UI_ALIGN_START;
    }
    *len = align == UI_ALIGN_FILL ? cell : CORE_MIN(want, cell);
    switch (align) {
    case UI_ALIGN_CENTER:
        return start + (cell - *len) / 2;
    case UI_ALIGN_END:
        return start + cell - *len;
    default:
        return start;
    }
}

UISize UIGrid::preferredSize() const
{
    Measure across(columnCount()), down(rowCount());
    measure(UI_HORIZONTAL, &across);
    measure(UI_VERTICAL, &down);
    return UISize(across.total, down.total);
}

UISize UIGrid::minimumSize() const
{
    Measure across(columnCount()), down(rowCount());
    measure(UI_HORIZONTAL, &across, true);
    measure(UI_VERTICAL, &down, true);
    return UISize(across.total, down.total);
}

bool UIGrid::expanding(UIOrientation o) const
{
    const Lines &lines = _lines[o];
    size_t k;
    int i;
    for (i = 0; i < lines.count; i++) {
        if (lines.stretch[i] > 0) {
            return true;
        }
    }
    for (k = 0; k < _cells.count; k++) {
        const Cell &c = *CORE_ARRAY_AT(&_cells, Cell, k);
        if (c.w->visible() && c.w->expanding(o)) {
            return true;
        }
    }
    return false;
}

void UIGrid::layout()
{
    Measure across(columnCount()), down(rowCount());
    Measure leastAcross(columnCount()), leastDown(rowCount());
    Measure *m[2] = { &across, &down };   /* by UIOrientation */
    Measure *least[2] = { &leastAcross, &leastDown };
    size_t k;
    int o;

    if (!look()) {
        return;   /* the gaps and preferred sizes need the look */
    }
    for (o = 0; o < 2; o++) {
        measure((UIOrientation)o, m[o]);
        measure((UIOrientation)o, least[o], true);
        share((UIOrientation)o, size().along((UIOrientation)o), m[o], *least[o]);
    }
    for (k = 0; k < _cells.count; k++) {
        const Cell &c = *CORE_ARRAY_AT(&_cells, Cell, k);
        UISize want = c.w->preferredSize();
        int pos[2], len[2];
        if (!c.w->visible()) {
            continue;
        }
        for (o = 0; o < 2; o++) {
            const Measure &a = *m[o];
            int s = c.start[o], e = s + c.span[o] - 1;
            int cell = a.pos[e] + a.size[e] - a.pos[s];
            pos[o] = placeInCell(c.align[o], c.w->expanding((UIOrientation)o),
                                 (UIOrientation)o, a.pos[s], cell,
                                 want.along((UIOrientation)o), &len[o]);
        }
        c.w->setRect(UIRect(pos[UI_HORIZONTAL], pos[UI_VERTICAL], len[UI_HORIZONTAL],
                            len[UI_VERTICAL]));
    }
}
