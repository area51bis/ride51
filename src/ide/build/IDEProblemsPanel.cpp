#include "ide/build/IDEProblemsPanel.h"

#include "core/path.h"

#include <stdint.h>

static const UIIcon SEVERITY_ICONS[IDE_SEVERITY_COUNT] = {
    UI_ICON_NONE, UI_ICON_INFO, UI_ICON_INFO, UI_ICON_WARNING, UI_ICON_ERROR,
};

static const char *const SEVERITY_NAMES[IDE_SEVERITY_COUNT] = {
    "", "Note", "Information", "Warning", "Error",
};

IDEProblemsPanel::IDEProblemsPanel(IDEDiagnosticNavigator *navigator)
    : UIDockPanel("problems", "&Problems", UI_DOCK_BOTTOM), _tree(new UITreeView()),
      _navigator(navigator)
{
    setContent(_tree);
}

/* Node data: the diagnostic's index + 1 (0: a file's node). */
int IDEProblemsPanel::diagnosticOf(const UITreeNode *node)
{
    return node ? (int)(intptr_t)node->data() - 1 : -1;
}

/* The node of `file` under the root, made (in the order files come) when
 * missing. Until nameFileNode, a file's node holds the file's full path. */
static UITreeNode *fileNode(UITreeNode *root, const UIString &file)
{
    int         i;
    UITreeNode *node;
    for (i = 0; i < root->childCount(); i++) {
        if (root->child(i)->text().equals(file.cStr())) {
            return root->child(i);
        }
    }
    node = root->addChild(file.cStr());
    node->setIcon(file.empty() ? UI_ICON_NONE : UI_ICON_FILE);
    return node;
}

/* "hello.c: 1 error, 2 warnings", from the full path its node holds. */
static void nameFileNode(UITreeNode *node)
{
    int        errors = 0, warnings = 0, i;
    CoreStrBuf text;
    CoreStr    name = core_path_filename(core_str_from_cstr(node->text().cStr()));

    for (i = 0; i < node->childCount(); i++) {
        const UIIcon icon = node->child(i)->icon();
        errors += icon == UI_ICON_ERROR;
        warnings += icon == UI_ICON_WARNING;
    }
    core_strbuf_init(&text);
    if (name.len > 0) {
        core_strbuf_append_str(&text, name);
    } else {
        core_strbuf_append_cstr(&text, "Without a file");
    }
    core_strbuf_append_fmt(&text, ": %d error%s, %d warning%s", errors, errors == 1 ? "" : "s",
                           warnings, warnings == 1 ? "" : "s");
    node->setText(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
}

void IDEProblemsPanel::setDiagnostics(const IDEDiagnosticParser &parser)
{
    UITreeNode *root = _tree->root();
    CoreStrBuf  text;
    int         i, k;

    _tree->clear();
    core_strbuf_init(&text);
    for (i = 0; i < parser.count(); i++) {
        const IDEDiagnostic &d = parser.at(i);
        UITreeNode          *node;
        core_strbuf_clear(&text);
        if (d.line > 0) {
            core_strbuf_append_fmt(&text, "%d: ", d.line);
        }
        core_strbuf_append_cstr(&text, SEVERITY_NAMES[d.severity]);
        if (!d.code.empty()) {
            core_strbuf_append_fmt(&text, " %s", d.code.cStr());
        }
        core_strbuf_append_fmt(&text, ": %s", d.message.cStr());
        node = fileNode(root, d.file)->addChild(core_strbuf_cstr(&text));
        node->setIcon(SEVERITY_ICONS[d.severity]);
        node->setData((void *)(intptr_t)(i + 1));
        for (k = 0; k < d.notes.count(); k++) {
            UITreeNode *note = node->addChild(d.notes.at(k).cStr());
            note->setIcon(UI_ICON_INFO);
            note->setData((void *)(intptr_t)(i + 1));
        }
    }
    core_strbuf_fini(&text);
    for (i = 0; i < root->childCount(); i++) {
        nameFileNode(root->child(i));
        root->child(i)->setExpanded(true);
    }
    if (root->childCount() > 0) {
        _tree->setSelectedNode(root->child(0));
    }
}

UITreeNode *IDEProblemsPanel::nodeOf(int index) const
{
    UITreeNode *root = _tree->root();
    int         i, k;
    for (i = 0; i < root->childCount(); i++) {
        for (k = 0; k < root->child(i)->childCount(); k++) {
            if (diagnosticOf(root->child(i)->child(k)) == index) {
                return root->child(i)->child(k);
            }
        }
    }
    return NULL;
}

void IDEProblemsPanel::select(int index)
{
    UITreeNode *node = nodeOf(index);
    if (node) {
        node->parent()->setExpanded(true);
        _tree->setSelectedNode(node);
    }
}

bool IDEProblemsPanel::onNotify(const UINotification &n)
{
    int diagnostic;
    if (n.source != _tree || n.kind != UI_NOTIFY_ACTIVATED) {
        return UIDockPanel::onNotify(n);
    }
    diagnostic = diagnosticOf(_tree->selectedNode());
    if (diagnostic < 0) {
        return false;   /* a file's node: the tree expands or collapses it */
    }
    _navigator->showDiagnostic(diagnostic);
    return true;
}
