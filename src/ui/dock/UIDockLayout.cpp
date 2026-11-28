#include "ui/dock/UIDockLayout.h"

#include "core/log.h"
#include "ui/UIScreen.h"

/* Deeper docked trees are not read (a layout has a few levels). */
enum { MAX_DEPTH = 32, MAX_SIZE = 1 << 20 };

static const char *const ORIENTATION_NAMES[] = { "horizontal", "vertical" };   /* UIOrientation */
static const char *const SIDE_NAMES[] = { "left", "right", "top", "bottom" };  /* UIDockSide */
static const char *const MODE_NAMES[UI_DOCK_MODE_COUNT] = { "docked", "float", "window" };

/* ---- Writing ----------------------------------------------------------- */

static void writeKey(CoreJsonWriter *w, const char *key)
{
    core_json_write_key(w, core_str_from_cstr(key));
}

static void writeString(CoreJsonWriter *w, const UIString &s)
{
    core_json_write_string(w, core_str_make(s.cStr(), s.length()));
}

static void writeInts(CoreJsonWriter *w, const int *values, int count)
{
    int i;
    core_json_write_begin_array(w);
    for (i = 0; i < count; i++) {
        core_json_write_integer(w, values[i]);
    }
    core_json_write_end_array(w);
}

void UIDockLayout::writeGroup(const UIDockGroup *group, CoreJsonWriter *w)
{
    int i;
    writeKey(w, "panels");
    core_json_write_begin_array(w);
    for (i = 0; i < group->panelCount(); i++) {
        writeString(w, group->panel(i)->id());
    }
    core_json_write_end_array(w);
    if (group->current()) {
        writeKey(w, "current");
        writeString(w, group->current()->id());
    }
}

void UIDockLayout::writeNode(const UIDockNode *node, CoreJsonWriter *w)
{
    const UIDockSplit *s;
    int i;
    switch (node->kind()) {
    case UI_DOCK_DOCUMENTS:
        core_json_write_string(w, CORE_STR_LIT("documents"));
        return;
    case UI_DOCK_GROUP:
        core_json_write_begin_object(w);
        writeGroup(static_cast<const UIDockGroup *>(node), w);
        core_json_write_end_object(w);
        return;
    case UI_DOCK_SPLIT:
        s = static_cast<const UIDockSplit *>(node);
        core_json_write_begin_object(w);
        writeKey(w, "split");
        core_json_write_string(w, core_str_from_cstr(ORIENTATION_NAMES[s->orientation()]));
        writeKey(w, "panes");
        core_json_write_begin_array(w);
        for (i = 0; i < s->count(); i++) {
            core_json_write_begin_object(w);
            writeKey(w, "size");
            core_json_write_integer(w, s->size(i));
            writeKey(w, "node");
            writeNode(s->child(i), w);
            core_json_write_end_object(w);
        }
        core_json_write_end_array(w);
        core_json_write_end_object(w);
        return;
    }
}

void UIDockLayout::writePanels(const UIDockArea &area, CoreJsonWriter *w)
{
    int i;
    writeKey(w, "panels");
    core_json_write_begin_object(w);
    for (i = 0; i < area.panelCount(); i++) {
        const UIDockPanel *p = area.panel(i);
        core_json_write_key(w, core_str_make(p->id().cStr(), p->id().length()));
        core_json_write_begin_object(w);
        writeKey(w, "mode");
        core_json_write_string(w, core_str_from_cstr(MODE_NAMES[p->_mode]));
        writeKey(w, "anchor");
        core_json_write_string(w, core_str_from_cstr(SIDE_NAMES[p->_anchor]));
        {
            const UIDockGroup *g = p->group();
            UISize size = g && g->placement() == UIDockGroup::WINDOW
                              ? area._host->windowSize(g)   /* open: its size now */
                              : p->_windowSize;
            if (size.w > 0 && size.h > 0) {
                int wh[2];
                wh[0] = size.w;
                wh[1] = size.h;
                writeKey(w, "windowSize");
                writeInts(w, wh, 2);
            }
        }
        if (p->_dockedSize > 0) {
            writeKey(w, "dockedSize");
            core_json_write_integer(w, p->_dockedSize);
        }
        core_json_write_end_object(w);
    }
    core_json_write_end_object(w);
}

/* The pixels of the area's unit (8 x 16 in the retro style at scale 1, 1 x
 * 1 in the modern one); 1 x 1 off a screen. */
static UISize unitOf(const UIDockArea &area)
{
    const UIScreen *s = area.screen();
    return s ? UISize(s->surface()->unitWidth(), s->surface()->unitHeight()) : UISize(1, 1);
}

void UIDockLayout::write(const UIDockArea &area, CoreJsonWriter *w)
{
    int i;
    UISize unit = unitOf(area);
    int wh[2];
    wh[0] = unit.w;
    wh[1] = unit.h;
    writeKey(w, "unit");
    writeInts(w, wh, 2);
    writeKey(w, "docked");
    writeNode(area._root, w);
    writeKey(w, "floating");
    core_json_write_begin_array(w);
    for (i = 0; i < area.floatCount(); i++) {
        UIDockGroup *f = area.floatAt(i);
        UIRect r = f->rect();
        int frame[4];
        frame[0] = r.x;
        frame[1] = r.y;
        frame[2] = r.w;
        frame[3] = r.h;
        core_json_write_begin_object(w);
        writeKey(w, "frame");
        writeInts(w, frame, 4);
        writeGroup(f, w);
        core_json_write_end_object(w);
    }
    core_json_write_end_array(w);
    writeKey(w, "hidden");
    core_json_write_begin_array(w);
    for (i = 0; i < area.panelCount(); i++) {
        if (area.panel(i)->hidden()) {
            writeString(w, area.panel(i)->id());
        }
    }
    core_json_write_end_array(w);
    writePanels(area, w);
}

/* Writes stored JSON text as a value (it was written by us: it parses). */
static void writeStored(CoreJsonWriter *w, const UIString &json)
{
    CoreArena arena;
    const CoreJsonValue *v;
    core_arena_init(&arena, 0);
    v = core_json_parse(&arena, json.cStr(), json.length(), NULL, NULL);
    if (v) {
        core_json_write_value(w, v);
    } else {
        core_json_write_null(w);
    }
    core_arena_fini(&arena);
}

void UIDockLayout::writeStore(const UIDockArea &area, CoreJsonWriter *w)
{
    size_t i;
    if (!area._defaultLayout.empty()) {
        writeKey(w, "default");
        writeStored(w, area._defaultLayout);
    }
    writeKey(w, "named");
    core_json_write_begin_array(w);
    for (i = 0; i < area._named.count; i++) {
        const UIDockArea::NamedLayout *n = *CORE_ARRAY_AT(&area._named,
                                                          UIDockArea::NamedLayout *, i);
        core_json_write_begin_object(w);
        writeKey(w, "name");
        writeString(w, n->name);
        writeKey(w, "layout");
        writeStored(w, n->json);
        core_json_write_end_object(w);
    }
    core_json_write_end_array(w);
}

/* ---- Reading ----------------------------------------------------------- */

struct UIDockLayout::Reader {
    UIDockArea *area;
    UIUnitConversion units;   /* from the layout's unit to the area's */
    bool        repaired;
    bool        documents;   /* the document area was placed */
    bool       *placed;      /* per panel index */
    bool       *named;       /* per panel index: under "panels" or "hidden" */

    void repair(const CoreJsonValue *v, const char *what)
    {
        repaired = true;
        core_log_warn("ui", "dock layout %u:%u: %s", v ? (unsigned)v->line : 0u,
                      v ? (unsigned)v->column : 0u, what);
    }

    /* The panel a JSON string names, or -1. */
    int panelIndex(const CoreJsonValue *id) const
    {
        int i;
        if (!id || id->type != CORE_JSON_STRING) {
            return -1;
        }
        for (i = 0; i < area->panelCount(); i++) {
            if (area->panel(i)->id().equals(id->as.string.ptr)) {
                return i;
            }
        }
        return -1;
    }
};

static bool isType(const CoreJsonValue *v, CoreJsonType type)
{
    return v && v->type == type;
}

/* An integer in [lo, hi] into *out. */
static bool readInt(const CoreJsonValue *v, int lo, int hi, int *out)
{
    if (!isType(v, CORE_JSON_NUMBER) || !v->as.number.is_integer ||
        v->as.number.integer < lo || v->as.number.integer > hi) {
        return false;
    }
    *out = (int)v->as.number.integer;
    return true;
}

/* The index of a string among `names`, or -1. */
static int nameIndex(const CoreJsonValue *v, const char *const *names, int count)
{
    int i;
    for (i = 0; isType(v, CORE_JSON_STRING) && i < count; i++) {
        if (core_str_eq_cstr(v->as.string, names[i])) {
            return i;
        }
    }
    return -1;
}

UIDockGroup *UIDockLayout::readGroup(Reader &r, const CoreJsonValue *v)
{
    const CoreJsonValue *panels = core_json_object_get(v, "panels");
    const CoreJsonValue *current = core_json_object_get(v, "current");
    UIDockGroup *group = new UIDockGroup(r.area);
    size_t i;

    if (!isType(panels, CORE_JSON_ARRAY)) {
        r.repair(v, "a group without a \"panels\" array is dropped");
        delete group;
        return NULL;
    }
    for (i = 0; i < panels->as.array.count; i++) {
        const CoreJsonValue *id = panels->as.array.items[i];
        int k = r.panelIndex(id);
        UIDockPanel *p = k >= 0 ? r.area->panel(k) : NULL;
        if (!p) {
            r.repair(id, "unknown panel dropped");
        } else if (r.placed[k]) {
            r.repair(id, "repeated panel dropped");
        } else if (p->_mode != UI_DOCK_MODE_DOCKED) {
            r.repair(id, "a panel listed as docked that is not goes by its mode");
        } else {
            r.placed[k] = true;
            group->addPanel(p);
        }
    }
    if (group->panelCount() == 0) {
        r.repair(v, "empty group dropped");
        delete group;
        return NULL;
    }
    if (current) {
        int k = r.panelIndex(current);
        if (k >= 0 && group->indexOf(r.area->panel(k)) >= 0) {
            group->setCurrent(r.area->panel(k));
        } else {
            r.repair(current, "the current panel is not in its group");
        }
    }
    return group;
}

UIDockNode *UIDockLayout::readSplit(Reader &r, const CoreJsonValue *v, int depth)
{
    const CoreJsonValue *panes = core_json_object_get(v, "panes");
    int k = nameIndex(core_json_object_get(v, "split"), ORIENTATION_NAMES, 2);
    UIDockSplit *split;
    size_t i;

    if (k < 0) {
        r.repair(v, "unknown split direction; split dropped");
        return NULL;
    }
    if (!isType(panes, CORE_JSON_ARRAY)) {
        r.repair(v, "a split without a \"panes\" array is dropped");
        return NULL;
    }
    split = new UIDockSplit((UIOrientation)k);
    for (i = 0; i < panes->as.array.count; i++) {
        const CoreJsonValue *pane = panes->as.array.items[i];
        UIDockNode *child;
        int size;
        if (!isType(pane, CORE_JSON_OBJECT)) {
            r.repair(pane, "a pane is not an object; dropped");
            continue;
        }
        child = readNode(r, core_json_object_get(pane, "node"), depth + 1);
        if (!child) {
            continue;
        }
        if (readInt(core_json_object_get(pane, "size"), 0, MAX_SIZE, &size)) {
            size = k == UI_HORIZONTAL ? r.units.x(size) : r.units.y(size);
        } else {
            r.repair(pane, "bad pane size; the default is used");
            size = r.area->defaultSize((UIOrientation)k);
        }
        split->insert(split->count(), child, size);
    }
    if (split->count() == 0) {
        delete split;
        return NULL;
    }
    if (split->count() == 1) {
        UIDockNode *only = split->take(0);
        r.repair(v, "a split with one pane is replaced by it");
        delete split;
        return only;
    }
    r.area->flatten(split);
    return split;
}

UIDockNode *UIDockLayout::readNode(Reader &r, const CoreJsonValue *v, int depth)
{
    if (depth > MAX_DEPTH) {
        r.repair(v, "the docked tree is too deep; the rest is dropped");
        return NULL;
    }
    if (isType(v, CORE_JSON_STRING) && core_str_eq_cstr(v->as.string, "documents")) {
        UIDockArea *a = r.area;
        if (r.documents) {
            r.repair(v, "the document area is repeated; dropped");
            return NULL;
        }
        r.documents = true;
        a->removeChild(a->_documents);   /* the root while reading */
        a->_root = NULL;
        return a->_documents;
    }
    if (isType(v, CORE_JSON_OBJECT) && core_json_object_get(v, "split")) {
        return readSplit(r, v, depth);
    }
    if (isType(v, CORE_JSON_OBJECT) && core_json_object_get(v, "panels")) {
        return readGroup(r, v);
    }
    r.repair(v, "not a node; dropped");
    return NULL;
}

/* A floating panel: the first panel listed; the list says it floats. */
void UIDockLayout::readFloat(Reader &r, const CoreJsonValue *v)
{
    const CoreJsonValue *frame = core_json_object_get(v, "frame");
    const CoreJsonValue *panels = core_json_object_get(v, "panels");
    UIDockPanel *p;
    UIRect f;
    int k;
    bool ok = isType(frame, CORE_JSON_ARRAY) && frame->as.array.count == 4;

    k = isType(panels, CORE_JSON_ARRAY) && panels->as.array.count > 0
            ? r.panelIndex(panels->as.array.items[0]) : -1;
    if (k < 0 || r.placed[k]) {
        r.repair(v, "a floating panel that is unknown or repeated is dropped");
        return;
    }
    if (panels->as.array.count > 1) {
        r.repair(v, "a floating panel holds one panel; the others go by their mode");
    }
    p = r.area->panel(k);
    r.placed[k] = true;
    p->_mode = UI_DOCK_MODE_FLOAT;
    ok = ok && readInt(frame->as.array.items[0], -MAX_SIZE, MAX_SIZE, &f.x) &&
         readInt(frame->as.array.items[1], -MAX_SIZE, MAX_SIZE, &f.y) &&
         readInt(frame->as.array.items[2], 1, MAX_SIZE, &f.w) &&
         readInt(frame->as.array.items[3], 1, MAX_SIZE, &f.h);
    if (ok) {
        f = r.units.rect(f);
    } else {
        r.repair(v, "bad frame of a floating panel; a default is used");
        f = r.area->defaultFloatFrame(p);
    }
    r.area->addFloat(p, f);
}

void UIDockLayout::readPanels(Reader &r, const CoreJsonValue *doc)
{
    const CoreJsonValue *panels = core_json_object_get(doc, "panels");
    size_t i;
    if (!panels) {
        return;
    }
    if (!isType(panels, CORE_JSON_OBJECT)) {
        r.repair(panels, "\"panels\" is not an object; ignored");
        return;
    }
    for (i = 0; i < panels->as.object.count; i++) {
        const CoreJsonMember &m = panels->as.object.members[i];
        UIDockPanel *p = r.area->findPanel(m.key.ptr);
        const CoreJsonValue *v = m.value;
        int k;
        if (!p || !isType(v, CORE_JSON_OBJECT)) {
            r.repair(v, "unknown panel, or not an object; ignored");
            continue;
        }
        for (k = 0; k < r.area->panelCount(); k++) {
            r.named[k] = r.named[k] || r.area->panel(k) == p;
        }
        k = nameIndex(core_json_object_get(v, "mode"), MODE_NAMES, UI_DOCK_MODE_COUNT);
        p->_mode = k >= 0 ? (UIDockMode)k : UI_DOCK_MODE_DOCKED;
        k = nameIndex(core_json_object_get(v, "anchor"), SIDE_NAMES, 4);
        p->_anchor = k >= 0 ? (UIDockSide)k : p->_defaultSide;
        v = core_json_object_get(v, "windowSize");
        if (v && !(isType(v, CORE_JSON_ARRAY) && v->as.array.count == 2 &&
                   readInt(v->as.array.items[0], 1, MAX_SIZE, &p->_windowSize.w) &&
                   readInt(v->as.array.items[1], 1, MAX_SIZE, &p->_windowSize.h))) {
            r.repair(v, "bad window size; a default is used");
            p->_windowSize = UISize();
        }
        p->_windowSize = r.units.size(p->_windowSize);
        if (readInt(core_json_object_get(m.value, "dockedSize"), 1, MAX_SIZE, &k)) {
            p->_dockedSize = uiDockSideOrientation(p->_anchor) == UI_HORIZONTAL
                                 ? r.units.x(k) : r.units.y(k);
        }
    }
}

/* Takes the panels out of a tree that is not used, and deletes it. */
void UIDockLayout::release(UIDockNode *node)
{
    int i;
    if (node->kind() == UI_DOCK_GROUP) {
        UIDockGroup *g = static_cast<UIDockGroup *>(node);
        while (g->panelCount() > 0) {
            g->takePanel(g->panel(0));
        }
    } else if (node->kind() == UI_DOCK_SPLIT) {
        UIDockSplit *s = static_cast<UIDockSplit *>(node);
        for (i = 0; i < s->count(); i++) {
            release(s->child(i));
        }
    }
    delete node;
}

UIDockLayoutResult UIDockLayout::read(UIDockArea &area, const CoreJsonValue *doc)
{
    const CoreJsonValue *docked = core_json_object_get(doc, "docked");
    const CoreJsonValue *floating = core_json_object_get(doc, "floating");
    const CoreJsonValue *hidden = core_json_object_get(doc, "hidden");
    const CoreJsonValue *unit = core_json_object_get(doc, "unit");
    UISize here = unitOf(area), saved = here;
    Reader r = { &area, UIUnitConversion(1, 1, 1, 1), false, false, NULL, NULL };
    UIDockNode *root;
    size_t i;
    int k;

    area.clearLayout();
    core_array_clear(&area._hiddenAll);
    if (unit && !(isType(unit, CORE_JSON_ARRAY) && unit->as.array.count == 2 &&
                  readInt(unit->as.array.items[0], 1, 1024, &saved.w) &&
                  readInt(unit->as.array.items[1], 1, 1024, &saved.h))) {
        r.repair(unit, "bad unit; the area's is used");
        saved = here;
    }
    r.units = UIUnitConversion(saved.w, here.w, saved.h, here.h);
    r.placed = new bool[area.panelCount() > 0 ? area.panelCount() : 1];
    r.named = new bool[area.panelCount() > 0 ? area.panelCount() : 1];
    for (k = 0; k < area.panelCount(); k++) {
        UIDockPanel *p = area.panel(k);
        r.placed[k] = false;
        r.named[k] = false;
        p->_hidden = false;
        p->_mode = UI_DOCK_MODE_DOCKED;
        p->_anchor = p->_defaultSide;
        p->_floatFrame = UIRect();
        p->_windowSize = UISize();
        p->_dockedSize = 0;
    }
    readPanels(r, doc);
    /* Hidden first: what shows decides how the splits fit their panes. */
    if (isType(hidden, CORE_JSON_ARRAY)) {
        for (i = 0; i < hidden->as.array.count; i++) {
            k = r.panelIndex(hidden->as.array.items[i]);
            if (k >= 0) {
                area.panel(k)->_hidden = true;
                r.named[k] = true;
            } else {
                r.repair(hidden->as.array.items[i], "unknown hidden panel ignored");
            }
        }
    } else if (hidden) {
        r.repair(hidden, "\"hidden\" is not an array; ignored");
    }
    root = readNode(r, docked, 0);
    if (!r.documents) {
        if (root) {
            release(root);
        }
        delete[] r.placed;
        delete[] r.named;
        core_log_warn("ui", "dock layout: no document area in the docked tree; "
                            "the default layout is used");
        area.resetLayout();
        return UI_DOCK_LAYOUT_DEFAULT;
    }
    area.refreshNode(root);   /* stretch panes before the first fit */
    area.setRootNode(root);
    if (isType(floating, CORE_JSON_ARRAY)) {
        for (i = 0; i < floating->as.array.count; i++) {
            readFloat(r, floating->as.array.items[i]);
        }
    } else if (floating) {
        r.repair(floating, "\"floating\" is not an array; ignored");
    }
    for (k = 0; k < area.panelCount(); k++) {
        UIDockPanel *p = area.panel(k);
        if (!r.placed[k] && !r.named[k]) {   /* new since the layout was saved */
            p->_hidden = !p->_shownByDefault;
        }
        if (!r.placed[k]) {
            area.place(p);
        }
    }
    delete[] r.placed;
    delete[] r.named;
    area.restack();
    area.refresh();
    return r.repaired ? UI_DOCK_LAYOUT_REPAIRED : UI_DOCK_LAYOUT_LOADED;
}

/* Keeps a layout value as compact JSON text. */
static void keepJson(const CoreJsonValue *v, UIString *out)
{
    CoreStrBuf text;
    CoreJsonWriter w;
    core_strbuf_init(&text);
    core_json_writer_init(&w, &text, 0);
    core_json_write_value(&w, v);
    out->set(core_strbuf_cstr(&text), text.len);
    core_strbuf_fini(&text);
}

void UIDockLayout::readStore(UIDockArea &area, const CoreJsonValue *doc)
{
    const CoreJsonValue *def = core_json_object_get(doc, "default");
    const CoreJsonValue *named = core_json_object_get(doc, "named");
    size_t i;

    area._defaultLayout.set("");
    if (isType(def, CORE_JSON_OBJECT)) {
        keepJson(def, &area._defaultLayout);
    }
    for (i = 0; i < area._named.count; i++) {
        delete *CORE_ARRAY_AT(&area._named, UIDockArea::NamedLayout *, i);
    }
    core_array_clear(&area._named);
    for (i = 0; isType(named, CORE_JSON_ARRAY) && i < named->as.array.count; i++) {
        const CoreJsonValue *n = named->as.array.items[i];
        const CoreJsonValue *name = core_json_object_get(n, "name");
        const CoreJsonValue *layout = core_json_object_get(n, "layout");
        UIDockArea::NamedLayout *k;
        if (!isType(name, CORE_JSON_STRING) || name->as.string.len == 0 ||
            !isType(layout, CORE_JSON_OBJECT)) {
            core_log_warn("ui", "dock layout %u:%u: a named layout is not valid; dropped",
                          (unsigned)n->line, (unsigned)n->column);
            continue;
        }
        k = new UIDockArea::NamedLayout;
        k->name.set(name->as.string.ptr, name->as.string.len);
        keepJson(layout, &k->json);
        core_array_append(&area._named, &k);
    }
}

/* ---- Invariants -------------------------------------------------------- */

static bool fail(CoreStrBuf *why, const char *what)
{
    if (why) {
        core_strbuf_clear(why);
        core_strbuf_append_cstr(why, what);
    }
    return false;
}

/* The mode of the panels of a group, by where it is. */
static UIDockMode modeOf(const UIDockGroup *g)
{
    static const UIDockMode MODES[] = { UI_DOCK_MODE_DOCKED, UI_DOCK_MODE_FLOAT,
                                        UI_DOCK_MODE_WINDOW };   /* by Placement */
    return MODES[g->placement()];
}

bool UIDockLayout::checkGroup(const UIDockArea &area, const UIDockGroup *g, int *seen,
                              CoreStrBuf *why)
{
    int i, k;
    if (g->panelCount() == 0) {
        return fail(why, "empty group");
    }
    if (!g->docked() && g->panelCount() != 1) {
        return fail(why, "a floating or window group with more than one panel");
    }
    if (!g->current() || g->indexOf(g->current()) < 0) {
        return fail(why, "a group's current panel is not in it");
    }
    for (i = 0; i < g->panelCount(); i++) {
        const UIDockPanel *p = g->panel(i);
        if (p->parent() != g) {
            return fail(why, "a panel is not a child of its group");
        }
        if (modeOf(g) != p->mode()) {
            return fail(why, "a panel's mode does not match where it is");
        }
        for (k = 0; k < area.panelCount() && area.panel(k) != p; k++) {
        }
        if (k == area.panelCount()) {
            return fail(why, "a group holds a panel the area does not know");
        }
        seen[k]++;
    }
    return true;
}

bool UIDockLayout::checkNode(const UIDockArea &area, const UIDockNode *node, int *documents,
                             int *seen, CoreStrBuf *why)
{
    const UIDockSplit *s;
    int i;
    switch (node->kind()) {
    case UI_DOCK_DOCUMENTS:
        if (node != area._documents) {
            return fail(why, "a second document area");
        }
        (*documents)++;
        return true;
    case UI_DOCK_GROUP:
        if (!static_cast<const UIDockGroup *>(node)->docked()) {
            return fail(why, "a group in the tree that is not docked");
        }
        return checkGroup(area, static_cast<const UIDockGroup *>(node), seen, why);
    case UI_DOCK_SPLIT:
        s = static_cast<const UIDockSplit *>(node);
        if (s->count() < 2) {
            return fail(why, "a split with fewer than two panes");
        }
        for (i = 0; i < s->count(); i++) {
            const UIDockNode *c = s->child(i);
            if (c->parentSplit() != s) {
                return fail(why, "a node does not know its split");
            }
            if (c->kind() == UI_DOCK_SPLIT &&
                static_cast<const UIDockSplit *>(c)->orientation() == s->orientation()) {
                return fail(why, "nested splits of one direction");
            }
            if (!checkNode(area, c, documents, seen, why)) {
                return false;
            }
        }
        return true;
    }
    return fail(why, "unknown node kind");
}

/* The floating groups and those in windows. */
bool UIDockLayout::checkPlaces(const UIDockArea &area, int *seen, CoreStrBuf *why)
{
    int i;
    for (i = 0; i < area.floatCount(); i++) {
        UIDockGroup *g = area.floatAt(i);
        if (g->parent() != &area || !g->floating() || g->parentSplit()) {
            return fail(why, "a floating group is not well formed");
        }
        if (!checkGroup(area, g, seen, why)) {
            return false;
        }
    }
    for (i = 0; i < area.windowCount(); i++) {
        UIDockGroup *g = area.windowAt(i);
        if (!area._host || g->placement() != UIDockGroup::WINDOW || g->parentSplit() ||
            g->screen() == area.screen() || g->panel(0)->hidden()) {
            return fail(why, "a group in a window is not well formed");
        }
        if (!checkGroup(area, g, seen, why)) {
            return false;
        }
    }
    return true;
}

bool UIDockLayout::check(const UIDockArea &area, CoreStrBuf *why)
{
    int documents = 0, i;
    int *seen = new int[area.panelCount() > 0 ? area.panelCount() : 1];
    bool ok = true;

    for (i = 0; i < area.panelCount(); i++) {
        seen[i] = 0;
    }
    if (!area._root || area._root->parent() != &area || area._root->parentSplit()) {
        ok = fail(why, "the root is not a child of the area");
    }
    ok = ok && checkNode(area, area._root, &documents, seen, why);
    if (ok && documents != 1) {
        ok = fail(why, "the document area is not in the docked tree once");
    }
    ok = ok && checkPlaces(area, seen, why);
    for (i = 0; ok && i < area.panelCount(); i++) {
        const UIDockPanel *p = area.panel(i);
        /* Hidden in window mode: no group, no window. */
        int expected = p->mode() == UI_DOCK_MODE_WINDOW && p->hidden() ? 0 : 1;
        if (seen[i] != expected || (expected == 0 && p->parent())) {
            ok = fail(why, "a panel is not in exactly one group");
        }
    }
    delete[] seen;
    return ok;
}
