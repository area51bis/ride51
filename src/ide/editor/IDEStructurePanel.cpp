#include "ide/editor/IDEStructurePanel.h"

#include "ui/text/UITokenStyle.h"

static const char NOTHING[] = "Nothing to show";

/* A node: a declaration and where its name is, or the "Nothing to show" line (no place). */
class IDEStructurePanel::Node : public UITreeNode {
public:
    Node(const char *text, UITextPos where, bool hasPlace)
        : UITreeNode(text), at(where), place(hasPlace)
    {
    }
    UITextPos at;
    bool      place;
};

IDEStructurePanel::IDEStructurePanel(IDEDocuments *documents, IDENavigator *navigator)
    : UIDockPanel("structure", "&Structure", UI_DOCK_LEFT), _documents(documents),
      _navigator(navigator), _tree(new UITreeView()), _page(documents->current()), _stale(true)
{
    setShortcut(UIShortcut('7', PLAT_MOD_ALT));   /* IntelliJ's */
    setShownByDefault(false);
    setContent(_tree);
    _documents->addListener(this);
    refresh();
}

IDEStructurePanel::~IDEStructurePanel()
{
    detach();
}

void IDEStructurePanel::detach()
{
    if (_documents != NULL) {
        _documents->removeListener(this);
        _documents = NULL;
        _navigator = NULL;
        _page = NULL;
    }
}

/* ---- The document --------------------------------------------------------------- */

void IDEStructurePanel::documentShown(IDEEditorPage *page)
{
    if (page != _page) {   /* the same one again (a jump in it): the tree stays */
        _page = page;
        refresh();
    }
}

void IDEStructurePanel::documentClosing(IDEEditorPage *page)
{
    if (page == _page) {
        _page = NULL;
        refresh();
    }
}

void IDEStructurePanel::documentAnalyzed(IDEEditorPage *page)
{
    if (page == _page) {
        refresh();
    }
}

void IDEStructurePanel::refresh()
{
    if (hidden() || !visibleOnScreen()) {
        _stale = true;   /* made when it shows (layout) */
    } else {
        rebuild();
    }
}

void IDEStructurePanel::layout()
{
    UIDockPanel::layout();
    if (_stale && !hidden()) {
        rebuild();
    }
}

bool IDEStructurePanel::goToSelected()
{
    const Node *n = static_cast<const Node *>(_tree->selectedNode());
    if (n == NULL || !n->place || _page == NULL || _navigator == NULL) {
        return false;
    }
    _navigator->goTo(_page, n->at);
    return true;
}

bool IDEStructurePanel::onNotify(const UINotification &n)
{
    if (n.source == _tree && n.kind == UI_NOTIFY_ACTIVATED && goToSelected()) {
        return true;
    }
    return UIDockPanel::onNotify(n);
}

/* ---- Its state: the nodes closed, the one chosen --------------------------------- */

/* `file`, then the texts from the tree's top to `node`, a line each. */
static void keyOf(const UITreeNode *node, const UIString &file, UIString *out)
{
    CoreArray  chain;   /* const UITreeNode *: `node` and its ancestors */
    CoreStrBuf key;
    core_array_init(&chain, sizeof(const UITreeNode *));
    core_strbuf_init(&key);
    for (; node != NULL && node->parent() != NULL; node = node->parent()) {
        core_array_append(&chain, &node);
    }
    core_strbuf_append_cstr(&key, file.cStr());
    for (size_t i = chain.count; i > 0; i--) {
        core_strbuf_append_char(&key, '\n');
        core_strbuf_append_cstr(&key, (*CORE_ARRAY_AT(&chain, const UITreeNode *, i - 1))
                                          ->text().cStr());
    }
    out->set(core_strbuf_cstr(&key));
    core_strbuf_fini(&key);
    core_array_fini(&chain);
}

/* Under `node`: the closed nodes with children remembered, the open ones forgotten. */
static void keepClosed(const UITreeNode *node, const UIString &file, UIStringList *closed)
{
    for (int i = 0; i < node->childCount(); i++) {
        const UITreeNode *c = node->child(i);
        UIString          key;
        int               at;
        if (c->childCount() == 0) {
            continue;
        }
        keyOf(c, file, &key);
        at = closed->find(key.cStr());
        if (!c->expanded() && at < 0) {
            closed->add(key.cStr());
        } else if (c->expanded() && at >= 0) {
            closed->removeAt(at);
        }
        keepClosed(c, file, closed);
    }
}

/* Under `node` (apart from the view: no row changes), opens those not remembered closed; the
 * one whose key is `chosen` into `*found`. */
static void openNodes(UITreeNode *node, const UIString &file, const UIStringList &closed,
                      const UIString &chosen, UITreeNode **found)
{
    for (int i = 0; i < node->childCount(); i++) {
        UITreeNode *c = node->child(i);
        UIString    key;
        keyOf(c, file, &key);
        if (key.equals(chosen.cStr())) {
            *found = c;
        }
        if (c->childCount() > 0) {
            c->setExpanded(closed.find(key.cStr()) < 0);
            openNodes(c, file, closed, chosen, found);
        }
    }
}

/* ---- The declarations ----------------------------------------------------------- */

/* "name(params) : type" into `out`, the name with its class outside it ("Class::name");
 * returns where the name ends (the rest is dimmed). */
static size_t labelOf(const IDEDefinition &d, bool top, CoreStrBuf *out)
{
    size_t name;
    if (top && d.scope[0]) {
        core_strbuf_append_cstr(out, d.scope);
        core_strbuf_append_cstr(out, "::");
    }
    core_strbuf_append(out, d.name, d.nameLength);
    name = out->len;
    core_strbuf_append_cstr(out, d.params);
    if (d.kind != UI_TOKEN_TYPE && d.detail[0]) {
        core_strbuf_append_cstr(out, " : ");
        core_strbuf_append_cstr(out, d.detail);
    }
    return name;
}

/* Which declaration names each type without a name ("typedef struct { } Point", a variable of
 * "struct { }"), its members' place: owner[unnamed] = its namer, else -1. */
static void namers(const IDEFileIndex &ix, const CoreArray &order, int *owner)
{
    for (int i = 0; i < ix.count(); i++) {
        owner[i] = -1;
    }
    for (size_t k = 0; k < order.count; k++) {
        int                  j = *CORE_ARRAY_AT(&order, int, k), first;
        const IDEDefinition &d = ix.at(j);
        if (d.isLocal() || d.unnamed() || d.typeName[0] != '@' ||
            ix.named(core_str_from_cstr(d.typeName), &first) == 0) {
            continue;
        }
        int u = ix.byName(first);
        if (owner[u] < 0 && d.parent != u) {
            owner[u] = j;
        }
    }
}

void IDEStructurePanel::addDeclarations(IDEEditorPage *page, UITreeNode *holder)
{
    const IDEFileIndex &ix = page->analysis()->index();
    CoreArray           order, nodes, owners;   /* int; Node *, int per definition */
    core_array_init(&order, sizeof(int));
    core_array_init(&nodes, sizeof(Node *));
    core_array_init(&owners, sizeof(int));
    core_array_resize(&nodes, (size_t)ix.count());
    core_array_resize(&owners, (size_t)ix.count());
    ix.inFileOrder(&order);
    namers(ix, order, CORE_ARRAY_DATA(&owners, int));
    Node **node = CORE_ARRAY_DATA(&nodes, Node *);
    int   *owner = CORE_ARRAY_DATA(&owners, int);
    for (int i = 0; i < ix.count(); i++) {
        const IDEDefinition &d = ix.at(i);
        CoreStrBuf           label;
        size_t               name;
        node[i] = NULL;
        if (d.isLocal() || d.unnamed()) {
            continue;
        }
        core_strbuf_init(&label);
        name = labelOf(d, d.parent < 0, &label);
        node[i] = new Node(core_strbuf_cstr(&label), uiTextPos(d.line, d.column), true);
        if (name < label.len) {
            node[i]->setAccent((int)name, UI_ROLE_LIST_DISABLED);
        }
        node[i]->setBadge(UITokenStyle::badge(d.kind), UITokenStyle::role(d.kind));
        core_strbuf_fini(&label);
    }
    for (size_t k = 0; k < order.count; k++) {   /* each under its type, in the file's order */
        int         i = *CORE_ARRAY_AT(&order, int, k), p = ix.at(i).parent;
        UITreeNode *under = holder;
        if (node[i] == NULL) {
            continue;
        }
        while (p >= 0) {
            if (!ix.at(p).unnamed()) {
                under = node[p] != NULL ? node[p] : holder;
                break;
            }
            if (owner[p] >= 0 && node[owner[p]] != NULL) {
                under = node[owner[p]];
                break;
            }
            p = ix.at(p).parent;
        }
        under->addChild(node[i]);
    }
    core_array_fini(&order);
    core_array_fini(&nodes);
    core_array_fini(&owners);
}

void IDEStructurePanel::rebuild()
{
    UIString    chosen, file(_page != NULL ? _page->path().cStr() : "");
    UITreeNode  holder("");
    UITreeNode *found = NULL;
    keepClosed(_tree->root(), _shownPath, &_collapsed);
    if (_tree->selectedNode() != NULL) {
        keyOf(_tree->selectedNode(), _shownPath, &chosen);
    }
    _stale = false;
    _shownPath = file;
    if (_page != NULL && _page->analysis() != NULL) {
        addDeclarations(_page, &holder);
    }
    if (holder.childCount() == 0) {
        holder.addChild(new Node(NOTHING, uiTextPos(0, 0), false));
    }
    openNodes(&holder, file, _collapsed, chosen, &found);
    _tree->clear();
    _tree->root()->takeChildren(&holder);
    _tree->setSelectedNode(found);
}
