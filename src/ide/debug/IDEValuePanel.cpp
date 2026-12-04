#include "ide/debug/IDEValuePanel.h"

#include "core/str.h"
#include "ui/UILook.h"
#include "ide/debug/IDEExpression.h"

#include <stdio.h>
#include <string.h>

/* A row of the tree: a variable, a part of one (a field, an element, what a pointer points
 * at), a group (Globals, type -1) or an expression's value. */
struct IDEValuePanel::Node {
    UIString    name;
    UIString    path;
    UIString    expression;   /* C's for it ("p->next[2]"), to set it; empty: none */
    UIString    shownType;    /* a row of no type of the program's: what it shows */
    UIString    shownValue;
    UIString    shownPlain;   /* the same in the default format */
    bool        shownNumber;  /* it is a number or a pointer (`number`) */
    uint64_t    number;
    unsigned    numberBits;
    IDEValueFormat format;    /* how its numbers show (its own, or its parent's) */
    bool        group;
    bool        opens;        /* such a row has a part: what the pointer an expression made
                               * points at (`pointee`, of type `type` when opened) */
    RdpAddress  pointee;
    int         pointeeType;
    int         parent;
    int         type;
    const char *note;    /* shown instead of a value; NULL */
    RdpAddress  at;      /* where its bytes are, when `read` or `hasAt` */
    bool        hasAt;
    bool        read;
    bool        ready;   /* `bytes` hold its value */
    CoreArray   bytes;   /* uint8_t */
    UIString    text;    /* a pointer to characters: the string it points at, quoted */

    Node()
        : shownNumber(false), number(0), numberBits(0), format(IDE_FORMAT_DEFAULT),
          group(false), opens(false), pointeeType(-1), parent(-1), type(-1), note(NULL),
          hasAt(false), read(false), ready(false)
    {
        memset(&at, 0, sizeof(at));
        memset(&pointee, 0, sizeof(pointee));
        core_array_init(&bytes, 1);
    }
    ~Node() { core_array_fini(&bytes); }

private:
    Node(const Node &);
    Node &operator=(const Node &);
};

/* A row of the tree: node `node` of the model; one that may open and is not open yet reads
 * its parts when it is opened. */
class IDEValuePanel::Row : public UITreeNode {
public:
    Row(IDEValuePanel *panel, int node, const char *text)
        : UITreeNode(text), _panel(panel), _node(node)
    {
        setData(this);
    }
    int node() const { return _node; }

protected:
    virtual void populate() { _panel->populate(this); }

private:
    IDEValuePanel *_panel;
    int            _node;
};

IDEValuePanel::IDEValuePanel()
    : _tree(new UITreeView()), _session(NULL), _frames(NULL), _frame(0), _stopSeen(0),
      _frameSeen(0), _formats(NULL), _menus(NULL), _place(IDE_VALUE_IN_PANEL)
{
    core_array_init(&_nodes, sizeof(Node *));
    addChild(_tree);
    _tree->setExpandAllLevels(MAX_LEVELS);   /* a list that points back at itself never ends */
    _tree->setScrollBarsWhenNeeded(true);
    showMessage("Not debugging.");
}

IDEValuePanel::~IDEValuePanel()
{
    _tree->clear();   /* its rows know this panel */
    clearNodes();
    core_array_fini(&_nodes);
}

void IDEValuePanel::layout()
{
    _tree->setRect(localRect());
}

UISize IDEValuePanel::preferredSize() const
{
    const UILook *l = look();
    int           chars = 0, rows = CORE_MIN(_tree->rowCount(), (int)MAX_SHOWN_ROWS);
    if (!l) {
        return size();
    }
    for (int i = 0; i < _tree->rowCount(); i++) {
        const UITreeNode *n = _tree->nodeAt(i);
        chars = CORE_MAX(chars, 2 * n->depth() + 3 + (int)n->text().charCount());
    }
    chars = CORE_MIN(chars, (int)MAX_SHOWN_CHARS);
    return UISize(chars * l->charWidth() + l->scrollBarThickness(),
                  CORE_MAX(rows, 1) * l->lineHeight());
}

void IDEValuePanel::clearNodes()
{
    for (size_t i = 0; i < _nodes.count; i++) {
        delete node((int)i);
    }
    core_array_clear(&_nodes);
}

int IDEValuePanel::addNode(int parent, const char *name, const char *path, int type,
                           const char *expression)
{
    Node *n = new Node();
    n->name.set(name);
    n->path.set(path);
    n->expression.set(expression != NULL ? expression : "");
    n->parent = parent;
    n->type = type;
    {   /* its own format, or its parent's */
        IDEValueFormat inherited = parent >= 0 ? node(parent)->format : IDE_FORMAT_DEFAULT;
        n->format = _formats ? _formats->resolve(n->expression.cStr(), inherited) : inherited;
    }
    core_array_append(&_nodes, &n);
    return (int)_nodes.count - 1;
}

/* `v`'s node: its bytes (from a register), or where to read them, or why it has none. */
int IDEValuePanel::addVariable(int parent, const char *prefix, const IDEVariable &v)
{
    CoreStrBuf    path;
    IDEValuePlace place;
    core_strbuf_init(&path);
    core_strbuf_append_fmt(&path, "%s%s", prefix, v.name);
    int   index = addNode(parent, v.name, core_strbuf_cstr(&path), v.type, v.name);
    Node *n = node(index);
    core_strbuf_fini(&path);
    _frames->place(v, _frame, &place);
    switch (place.kind) {
    case IDE_PLACE_MEMORY:
        n->at = place.at;
        n->read = true;
        n->hasAt = true;
        break;
    case IDE_PLACE_BYTES:
        core_array_resize(&n->bytes, place.size);
        memcpy(n->bytes.data, place.bytes, place.size);
        n->ready = true;
        break;
    case IDE_PLACE_NONE:
        n->note = place.note;
        break;
    }
    return index;
}

int IDEValuePanel::addGroup(const char *name, const char *path)
{
    int index = addNode(-1, name, path, -1, NULL);
    node(index)->group = true;
    return index;
}

void IDEValuePanel::addGroupParts(int group)
{
    CORE_UNUSED(group);
}

void IDEValuePanel::expandAtFirst(const char *path)
{
    if (_expanded.find(path) < 0) {
        _expanded.add(path);
    }
}

int IDEValuePanel::addValue(const char *name, const char *path, const char *expression,
                            const IDEExprValue &value, const char *error)
{
    int   index = addNode(-1, name, path, -1, expression);
    Node *n = node(index);
    if (error != NULL) {
        n->shownValue.set(error);
        n->shownPlain.set(error);
        return index;
    }
    if (value.kind == IDEExprValue::OBJECT) {   /* of the program's types: as variables are */
        n->type = value.type;
        n->at = value.at;
        n->hasAt = value.inMemory;
        if (value.hasBytes) {
            core_array_resize(&n->bytes, _session->symbols().variables().type(value.type).size);
            memcpy(n->bytes.data, value.bytes, n->bytes.count);
            n->ready = true;
        } else if (value.inMemory && value.bitSize == 0) {
            n->at = value.at;
            n->read = true;
        } else {
            IDEExprValue loaded = value;
            n->ready = IDEExpression::load(*_frames, &loaded);
            core_array_resize(&n->bytes, _session->symbols().variables().type(value.type).size);
            memcpy(n->bytes.data, loaded.bytes, n->bytes.count);
            n->note = n->ready ? NULL : "cannot be read";
        }
        return index;
    }
    IDEExpression::show(*_frames, value, &n->shownType, &n->shownValue, n->format);
    IDEExpression::show(*_frames, value, &n->shownType, &n->shownPlain);
    n->ready = true;
    if (value.kind == IDEExprValue::NUMBER) {
        n->shownNumber = true;
        n->number = (uint64_t)value.number;
        n->numberBits = value.reg >= 0 ? value.regWidth : 16;   /* a C int at least */
    } else if (value.kind == IDEExprValue::POINTER && !value.far) {
        n->shownNumber = true;
        n->number = value.address.offset;
        n->numberBits = 16;
    }
    /* a pointer the expression made: what it points at, when it is opened */
    if (value.kind == IDEExprValue::POINTER && value.levels == 1 && value.type >= 0 &&
        _session->symbols().variables().type(value.type).size > 0 &&
        !n->shownValue.equals("NULL")) {
        n->opens = true;
        n->pointee = value.address;
        n->pointeeType = value.type;
    }
    return index;
}

/* The nodes from `from` on that are in memory, read in one request. */
void IDEValuePanel::readNodes(int from)
{
    CoreArray reads, which;
    core_array_init(&reads, sizeof(RdpRead));
    core_array_init(&which, sizeof(int));
    for (int i = from; i < (int)_nodes.count; i++) {
        Node *n = *CORE_ARRAY_AT(&_nodes, Node *, (size_t)i);
        if (n->read && n->type >= 0) {
            RdpRead *r = (RdpRead *)core_array_push(&reads);
            core_array_resize(&n->bytes, _session->symbols().variables().type(n->type).size);
            r->at = n->at;
            r->size = (uint32_t)n->bytes.count;
            r->out = CORE_ARRAY_DATA(&n->bytes, uint8_t);
            r->ok = false;
            core_array_append(&which, &i);
        }
    }
    bool asked = reads.count == 0 ||
                 rdp_client_read(_session->client(), CORE_ARRAY_DATA(&reads, RdpRead),
                                 (unsigned)reads.count, NULL) == CORE_STATUS_OK;
    for (size_t k = 0; k < which.count; k++) {
        Node *n = *CORE_ARRAY_AT(&_nodes, Node *, (size_t)*CORE_ARRAY_AT(&which, int, k));
        n->ready = asked && CORE_ARRAY_AT(&reads, RdpRead, k)->ok;
        n->note = n->ready ? NULL : "cannot be read";
    }
    core_array_fini(&reads);
    core_array_fini(&which);
}

/* The strings the pointers to characters from `from` on point at (up to STRING_CHARS of each,
 * to their NUL), read in one request. */
void IDEValuePanel::readStrings(const IDEVariables &vars, int from)
{
    CoreArray reads, which;
    uint8_t   buffers[MAX_STRINGS][STRING_CHARS];
    core_array_init(&reads, sizeof(RdpRead));
    core_array_init(&which, sizeof(int));
    for (int i = from; i < (int)_nodes.count && reads.count < MAX_STRINGS; i++) {
        Node      *n = *CORE_ARRAY_AT(&_nodes, Node *, (size_t)i);
        RdpAddress to;
        if (!n->ready || n->type < 0) {
            continue;
        }
        const IDEType &t = vars.type(n->type);
        if (t.kind != IDE_TYPE_POINTER || t.element < 0 ||
            vars.type(t.element).kind != IDE_TYPE_CHAR || vars.type(t.element).size != 1 ||
            n->bytes.count < t.size || !_frames->pointee(t, CORE_ARRAY_DATA(&n->bytes, uint8_t),
                                                         &to)) {
            continue;
        }
        RdpRead *r = (RdpRead *)core_array_push(&reads);
        r->at = to;
        r->size = STRING_CHARS;
        r->out = buffers[reads.count - 1];
        r->ok = false;
        core_array_append(&which, &i);
    }
    if (reads.count > 0 &&
        rdp_client_read(_session->client(), CORE_ARRAY_DATA(&reads, RdpRead),
                        (unsigned)reads.count, NULL) == CORE_STATUS_OK) {
        for (size_t k = 0; k < which.count; k++) {
            const RdpRead *r = CORE_ARRAY_AT(&reads, RdpRead, k);
            Node *n = *CORE_ARRAY_AT(&_nodes, Node *, (size_t)*CORE_ARRAY_AT(&which, int, k));
            if (r->ok) {
                ideFormatString(STRING_CHARS, r->out, &n->text);
            }
        }
    }
    core_array_fini(&reads);
    core_array_fini(&which);
}

/* Node `i`'s parts: a struct's fields and an array's elements from its bytes, what a pointer
 * points at (to be read), a group's, what a pointer an expression made points at. */
void IDEValuePanel::addParts(const IDEVariables &vars, int i)
{
    Node *n = node(i);
    char  name[160], path[400], expr[400];
    if (n->group) {
        addGroupParts(i);
        return;
    }
    if (n->opens) {
        unsigned elements = _formats ? _formats->arrayOf(n->expression.cStr()) : 0;
        if (elements > 0) {
            addElements(i, n->pointeeType, n->pointee, elements);
            return;
        }
        snprintf(path, sizeof(path), "%s*", n->path.cStr());
        snprintf(expr, sizeof(expr), "*(%s)", n->expression.cStr());
        int c = addNode(i, "*", path, n->pointeeType, expr);
        node(c)->at = node(i)->pointee;
        node(c)->read = true;
        node(c)->hasAt = true;
        return;
    }
    if (!n->ready || n->type < 0) {
        return;
    }
    const IDEType &t = vars.type(n->type);
    unsigned       elements = CORE_MIN(t.count, (unsigned)MAX_ELEMENTS);
    int            count = t.kind == IDE_TYPE_STRUCT  ? t.members
                           : t.kind == IDE_TYPE_ARRAY ? (int)elements
                                                      : 0;
    for (int k = 0; k < count; k++) {
        const IDEField *f = t.kind == IDE_TYPE_STRUCT ? &vars.field(t.first + k) : NULL;
        int      type = f ? f->type : t.element;
        unsigned offset = f ? f->offset : (unsigned)k * vars.type(t.element).size;
        unsigned size = vars.type(type).size;
        if (f) {
            snprintf(name, sizeof(name), "%s", f->name);
        } else {
            snprintf(name, sizeof(name), "[%d]", k);
        }
        n = node(i);
        snprintf(path, sizeof(path), "%s%s%s", n->path.cStr(), f ? "." : "", name);
        snprintf(expr, sizeof(expr), "%s%s%s", n->expression.cStr(), f ? "." : "", name);
        Node *c = node(addNode(i, name, path, type, n->expression.empty() ? NULL : expr));
        n = node(i);
        const uint8_t *bytes = CORE_ARRAY_DATA(&n->bytes, uint8_t);
        if (n->hasAt) {   /* its bytes are its parent's from `offset` (a bit field's too) */
            c->at = n->at;
            c->at.offset += offset;
            c->hasAt = true;
        }
        core_array_resize(&c->bytes, size);
        if (f != NULL) {
            c->ready = vars.fieldBytes(*f, bytes, n->bytes.count,
                                       CORE_ARRAY_DATA(&c->bytes, uint8_t));
        } else if (offset + size <= n->bytes.count) {
            memcpy(c->bytes.data, bytes + offset, size);
            c->ready = true;
        }
    }
    RdpAddress to;
    n = node(i);
    if (t.kind == IDE_TYPE_POINTER && vars.type(t.element).size > 0 &&
        n->bytes.count >= t.size &&
        _frames->pointee(t, CORE_ARRAY_DATA(&n->bytes, uint8_t), &to)) {
        unsigned shownAs = _formats ? _formats->arrayOf(n->expression.cStr()) : 0;
        if (shownAs > 0) {
            addElements(i, t.element, to, shownAs);
            return;
        }
        snprintf(name, sizeof(name), "*%s", n->name.cStr());
        snprintf(path, sizeof(path), "%s*", n->path.cStr());
        snprintf(expr, sizeof(expr), "*%s", n->expression.cStr());
        Node *c = node(addNode(i, name, path, t.element, n->expression.empty() ? NULL : expr));
        c->at = to;
        c->read = true;
        c->hasAt = true;
    }
}

void IDEValuePanel::addElements(int i, int type, const RdpAddress &to, unsigned count)
{
    unsigned size = _session->symbols().variables().type(type).size;
    char     name[32], path[400], expr[400];
    for (unsigned k = 0; k < count; k++) {
        const Node *n = node(i);
        snprintf(name, sizeof(name), "[%u]", k);
        snprintf(path, sizeof(path), "%s%s", n->path.cStr(), name);
        /* a pointer an expression made: (p + 1)[2] */
        snprintf(expr, sizeof(expr), n->opens ? "(%s)%s" : "%s%s", n->expression.cStr(), name);
        Node *c = node(addNode(i, name, path, type, n->expression.empty() ? NULL : expr));
        c->at = to;
        c->at.offset += (uint64_t)k * size;
        c->read = true;
        c->hasAt = true;
    }
}

bool IDEValuePanel::pointeeOf(const IDEVariables &vars, int i, RdpAddress *to, int *type) const
{
    const Node *n = node(i);
    if (n->opens) {
        *to = n->pointee;
        *type = n->pointeeType;
        return true;
    }
    if (n->type < 0 || !n->ready) {
        return false;
    }
    const IDEType &t = vars.type(n->type);
    *type = t.element;
    return t.kind == IDE_TYPE_POINTER && n->bytes.count >= t.size &&
           _frames->pointee(t, CORE_ARRAY_DATA(&n->bytes, const uint8_t), to);
}

/* From node `from` on, level by level: the nodes in memory read (and their strings), the
 * parts of those open added. */
void IDEValuePanel::readFrom(const IDEVariables &vars, int from)
{
    for (int level = 0; level < MAX_LEVELS && from < (int)_nodes.count; level++) {
        int next = (int)_nodes.count;
        readNodes(from);
        readStrings(vars, from);
        for (int i = from; i < next; i++) {
            if (_expanded.find(node(i)->path.cStr()) >= 0 && opens(vars, i)) {
                addParts(vars, i);
            }
        }
        from = next;
    }
}

bool IDEValuePanel::opens(const IDEVariables &vars, int i) const
{
    const Node *n = node(i);
    if (n->group || n->opens) {
        return true;
    }
    if (n->type < 0 || !n->ready) {
        return false;
    }
    const IDEType &t = vars.type(n->type);
    RdpAddress     to;
    return t.kind == IDE_TYPE_STRUCT || (t.kind == IDE_TYPE_ARRAY && t.count > 0) ||
           (t.kind == IDE_TYPE_POINTER && n->bytes.count >= t.size &&
            vars.type(t.element).size > 0 &&
            _frames->pointee(t, CORE_ARRAY_DATA(&n->bytes, const uint8_t), &to));
}

/* A pointer's value with the symbol it points at: "8027h (ship)". */
void IDEValuePanel::pointsAt(const IDEVariables &vars, const Node &n, UIString *value) const
{
    const IDEType &t = vars.type(n.type);
    UIString       symbol;
    RdpAddress     to;
    if (t.kind != IDE_TYPE_POINTER || n.bytes.count < t.size ||
        !_frames->pointee(t, CORE_ARRAY_DATA(&n.bytes, const uint8_t), &to)) {
        return;
    }
    _session->symbols().describe(to, &symbol, 0);
    if (symbol.length() > 0) {
        CoreStrBuf text;
        core_strbuf_init(&text);
        core_strbuf_append_fmt(&text, "%s (%s)", value->cStr(), symbol.cStr());
        value->set(core_strbuf_cstr(&text));
        core_strbuf_fini(&text);
    }
}

bool IDEValuePanel::changed(const char *path, const char *value) const
{
    int i = _beforePaths.find(path);
    return i >= 0 && !_beforeValues.at(i).equals(value);
}

/* Node `i`'s row: "name = {type} value", where its value starts (-1: none) and the value. */
void IDEValuePanel::rowText(const IDEVariables &vars, int i, IDEValueFormat as, UIString *text,
                            int *valueAt, UIString *value) const
{
    const Node *n = node(i);
    CoreStrBuf  line;
    UIString    type;
    core_strbuf_init(&line);
    core_strbuf_append_cstr(&line, n->name.cStr());
    *valueAt = -1;
    if (n->type < 0 && !n->group) {   /* a number, a pointer an expression made, or why not */
        if (!n->shownType.empty()) {
            core_strbuf_append_fmt(&line, " = {%s} ", n->shownType.cStr());
        } else {
            core_strbuf_append_cstr(&line, " = ");
        }
        *valueAt = (int)line.len;
        *value = as == IDE_FORMAT_DEFAULT ? n->shownPlain : n->shownValue;
    } else if (n->type >= 0) {
        vars.typeName(n->type, &type);
        if (n->ready) {
            vars.format(n->type, CORE_ARRAY_DATA(&n->bytes, const uint8_t), n->bytes.count,
                        VALUE_CHARS, value, as);
            pointsAt(vars, *n, value);
            if (!n->text.empty()) {
                CoreStrBuf with;
                core_strbuf_init(&with);
                core_strbuf_append_fmt(&with, "%s %s", value->cStr(), n->text.cStr());
                value->set(core_strbuf_cstr(&with), with.len);
                core_strbuf_fini(&with);
            }
        } else {
            value->set(n->note ? n->note : "?");
        }
        core_strbuf_append_fmt(&line, " = {%s} ", type.cStr());
        *valueAt = (int)line.len;
    }
    if (*valueAt >= 0) {
        core_strbuf_append_cstr(&line, value->cStr());
    }
    text->set(core_strbuf_cstr(&line), line.len);
    core_strbuf_fini(&line);
}

void IDEValuePanel::render(const IDEVariables &vars, int i, UITreeNode *parent)
{
    UIString text, value, plain, plainText;
    int      valueAt, plainAt;
    bool     parts = false;
    rowText(vars, i, node(i)->format, &text, &valueAt, &value);
    if (node(i)->format != IDE_FORMAT_DEFAULT) {   /* changed or not by the value, not its look */
        rowText(vars, i, IDE_FORMAT_DEFAULT, &plainText, &plainAt, &plain);
    } else {
        plain = value;
    }
    Row *row = new Row(this, i, text.cStr());
    if (valueAt >= 0) {
        if (node(i)->ready && changed(node(i)->path.cStr(), plain.cStr())) {
            row->setAccent(valueAt, UI_ROLE_DEBUG_CHANGED);
        }
        _nowPaths.add(node(i)->path.cStr());
        _nowValues.add(plain.cStr());
    }
    parent->addChild(row);
    for (size_t k = (size_t)i + 1; k < _nodes.count; k++) {
        if (node((int)k)->parent == i) {
            render(vars, (int)k, row);
            parts = true;
        }
    }
    if (parts) {
        row->setExpanded(true);
    } else {
        row->setLazy(opens(vars, i));   /* its parts read when it is opened */
    }
}

void IDEValuePanel::keepExpanded(const UITreeNode *from)
{
    for (int c = 0; c < from->childCount(); c++) {
        const UITreeNode *t = from->child(c);
        if (t->data() != NULL) {
            const char *path = node(static_cast<const Row *>(t)->node())->path.cStr();
            int         at = _expanded.find(path);
            if (t->expanded() && at < 0) {
                _expanded.add(path);
            } else if (!t->expanded() && at >= 0) {
                _expanded.removeAt(at);
            }
        }
        keepExpanded(t);
    }
}

void IDEValuePanel::showMessage(const char *text)
{
    _tree->clear();
    _tree->root()->addChild(text);
}

void IDEValuePanel::update(IDEDebugSession &session, const IDEFrames &frames, int frame)
{
    int row = _tree->selected();
    keepExpanded(_tree->root());   /* before the rows go */
    _session = &session;
    _frames = &frames;
    _frame = frame;
    _tree->clear();
    clearNodes();
    if (session.state() != IDE_DEBUG_STOPPED || session.description() == NULL ||
        frame >= frames.count()) {
        showMessage(ideDebugStateText(session));
        if (session.state() == IDE_DEBUG_IDLE || session.state() == IDE_DEBUG_ENDED) {
            _beforePaths.clear(), _beforeValues.clear(); /* the next program: nothing before */
            _nowPaths.clear(), _nowValues.clear();
        }
        return;
    }
    if (session.stops() != _stopSeen || frame != _frameSeen) { /* compare with the one before */
        _beforePaths.assign(_nowPaths);
        _beforeValues.assign(_nowValues);
        _stopSeen = session.stops();
        _frameSeen = frame;
    }
    _nowPaths.clear(), _nowValues.clear();
    const IDEVariables &vars = session.symbols().variables();
    addRoots();
    readFrom(vars, 0);
    for (size_t i = 0; i < _nodes.count; i++) {
        if (node((int)i)->parent < 0) {
            render(vars, (int)i, _tree->root());
        }
    }
    if (_nodes.count == 0) {
        showMessage(emptyText());
    }
    _tree->setSelected(row < _tree->rowCount() ? row : _tree->rowCount() - 1);
}

/* A row opened for the first time (lazy): its parts read, and theirs that were open. */
void IDEValuePanel::populate(Row *row)
{
    if (_session == NULL || _frames == NULL) {
        return;
    }
    const IDEVariables &vars = _session->symbols().variables();
    int i = row->node(), from = (int)_nodes.count;
    expandAtFirst(node(i)->path.cStr());
    addParts(vars, i);
    readFrom(vars, from);
    for (int k = from; k < (int)_nodes.count; k++) {
        if (node(k)->parent == i) {
            render(vars, k, row);
        }
    }
}

int IDEValuePanel::nodeOfRow(int row) const
{
    UITreeNode *t = _tree->nodeAt(row);
    return t != NULL && t->data() != NULL ? static_cast<Row *>(t)->node() : -1;
}

bool IDEValuePanel::editValue(int row, const char *text, UITreeView::RowEditor *editor)
{
    int      i = nodeOfRow(row), valueAt;
    UIString line, value;
    if (i < 0 || _session == NULL) {
        return false;
    }
    rowText(_session->symbols().variables(), i, node(i)->format, &line, &valueAt, &value);
    return valueAt >= 0 && _tree->editRow(row, (int)core_utf8_count(line.cStr(), (size_t)valueAt),
                                          text, editor);
}

/* Enter or a double click on a value without parts: the panel's activation (Set value). */
bool IDEValuePanel::onNotify(const UINotification &n)
{
    UITreeNode *row = _tree->selectedNode();
    if (n.source == _tree && n.kind == UI_NOTIFY_ACTIVATED && row != NULL &&
        !row->expandable() && _commands.activate()) {
        return true;
    }
    return UIWidget::onNotify(n);
}

const char *IDEValuePanel::expressionAt(int row) const
{
    int i = nodeOfRow(row);
    return i >= 0 ? node(i)->expression.cStr() : "";
}

bool IDEValuePanel::valueAt(int row, IDEValueRef *out) const
{
    int      i = nodeOfRow(row);
    UIString text;
    int      valueAt;
    out->clear();
    if (i < 0 || node(i)->group || _session == NULL) {
        return false;
    }
    const Node         *n = node(i);
    const IDEVariables &vars = _session->symbols().variables();
    const IDEType      *t = n->type >= 0 ? &vars.type(n->type) : NULL;
    RdpAddress          to;
    int                 element = -1;
    rowText(vars, i, n->format, &text, &valueAt, &out->value);
    if (t != NULL && n->ready) {
        vars.editText(n->type, CORE_ARRAY_DATA(&n->bytes, const uint8_t), n->bytes.count,
                      n->format, &out->edit);
    } else if (t == NULL && n->shownNumber && n->numberBits >= 8 && n->numberBits <= 64) {
        CoreStrBuf b;
        core_strbuf_init(&b);
        ideEditBits(n->number, n->numberBits, false, n->format, &b);
        out->edit.set(core_strbuf_cstr(&b), b.len);
        core_strbuf_fini(&b);
    } else {
        out->edit = out->value;
    }
    out->expression = n->expression;
    out->name = n->name;
    out->settable = !n->expression.empty();
    out->formats = t != NULL ? vars.takesFormat(n->type) : n->shownNumber;
    out->view = _formats;
    out->inMemory = n->hasAt;
    out->at = n->at;
    if (pointeeOf(vars, i, &to, &element)) {
        out->isAddress = true;
        out->target = to;
        out->pointer = element >= 0 && vars.type(element).size > 0;
    } else if (t != NULL && n->ready && t->size >= 2 && t->size <= 8 &&
               (t->kind == IDE_TYPE_INTEGER || t->kind == IDE_TYPE_ENUM)) {
        uint64_t v = 0;
        for (unsigned k = t->size; k > 0; k--) {
            v = v << 8 | CORE_ARRAY_DATA(&n->bytes, const uint8_t)[k - 1];
        }
        out->isAddress = ideAddressFromNumber(*_session, v, &out->target);
    } else if (t == NULL && n->shownNumber && n->numberBits >= 16) {
        out->isAddress = ideAddressFromNumber(*_session, n->number, &out->target);
    }
    return true;
}

void IDEValuePanel::expandAll(int row)
{
    UITreeNode *t = _tree->nodeAt(row);
    if (t != NULL) {
        t->expandAll(MAX_LEVELS);
    }
}

void IDEValuePanel::collapseAll()
{
    for (int i = 0; i < _tree->root()->childCount(); i++) {
        _tree->root()->child(i)->collapseAll();
    }
}

bool IDEValuePanel::isRootLine(int row) const
{
    int i = nodeOfRow(row);
    return i >= 0 && node(i)->parent < 0;
}

int IDEValuePanel::rootIndexAt(int row) const
{
    UITreeNode *t = _tree->nodeAt(row);
    if (t == NULL || t->data() == NULL) {
        return -1;
    }
    while (t->parent() != _tree->root()) {
        t = t->parent();
    }
    return t->index();
}

void IDEValuePanel::refresh()
{
    if (_session != NULL && _frames != NULL) {
        update(*_session, *_frames, _frame);
    }
}

bool IDEValuePanel::expand(int row, bool open)
{
    UITreeNode *t = _tree->nodeAt(row);
    if (t == NULL || !t->expandable() || t->expanded() == open) {
        return false;
    }
    t->setExpanded(open);
    return true;
}

bool IDEValuePanel::onKey(const UIKeyEvent &e)
{
    return _commands.key(e) || UIWidget::onKey(e);
}

/* The context menu of the row under the pointer (chosen first), or of the chosen one: its
 * value's, or the panel's commands on a row of no value. */
bool IDEValuePanel::onContextMenu(int x, int y, bool keyboard)
{
    IDEValueRef value;
    if (!keyboard) {
        UIPoint o = _tree->screenOrigin(), p = screenOrigin();
        int     row = _tree->itemAt(x + p.x - o.x, y + p.y - o.y);
        if (row >= 0) {
            _tree->setSelected(row);
        }
    }
    if (_menus != NULL && valueAt(currentRow(), &value)) {
        return _menus->openValueMenu(this, x, y, _place, value, this);
    }
    return _commands.contextMenu(this, x, y);
}
