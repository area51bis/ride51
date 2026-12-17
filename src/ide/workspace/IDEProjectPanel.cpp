#include "ide/workspace/IDEProjectPanel.h"

#include "ide/build/IDEProjectResources.h"
#include "ide/build/IDEResources.h"
#include "ide/workspace/IDEAddResourceDialog.h"
#include "ide/workspace/IDEResourcePropertiesDialog.h"

#include "core/alloc.h"
#include "core/path.h"
#include "ide/build/IDEToolchains.h"
#include "plat/fs.h"
#include "plat/process.h"
#include "ui/UIDirectoryListing.h"
#include "ui/widgets/UIBox.h"
#include "ui/widgets/UIInputDialog.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UIMessageBox.h"
#include "ui/widgets/UIPopupMenu.h"

#include <stdio.h>
#include <string.h>

enum { NAME_CHARS = 40, NAME_MAX = 255, TEXT_MAX = 1024 };

static const char MAIN_MARK[] = " (main)";

/* ---- Nodes ------------------------------------------------------------------ */

/* A node: what it is and its file or directory. A folder (or a root) is
 * read when it is first opened; `skip` are the directories it leaves out
 * (the project's build and dist), `main` the file marked as the main. A
 * resource's file, kind or resource with variants (D-143, D-156) knows the
 * resources' folder it stands for (`base`) and the one it is in (`walked`:
 * a variants', res-snes, or the same). */
class IDEProjectPanel::Node : public UITreeNode {
public:
    Node(Kind nodeKind, const char *text, const char *nodePath)
        : UITreeNode(text), kind(nodeKind), path(nodePath), skip(NULL), main(NULL),
          workspace(NULL)
    {
        static const UIIcon ICONS[] = { UI_ICON_NONE,   UI_ICON_BUILD,  UI_ICON_FOLDER,
                                        UI_ICON_FOLDER, UI_ICON_FOLDER, UI_ICON_FILE,
                                        UI_ICON_SETTINGS, UI_ICON_FOLDER, UI_ICON_FILE };
        setIcon(ICONS[nodeKind]);
        setLazy(nodeKind == NODE_ROOT || nodeKind == NODE_FOLDER);
    }

    Kind                kind;
    UIString            path;
    const UIStringList *skip;   /* the panel's; NULL: nothing left out */
    const UIString     *main;
    const IDEWorkspace *workspace;   /* a resource's: its project and active target */
    UIString            base;        /* a resource's: its resources' folder; "" if not one */
    UIString            walked;      /* the folder it is in: the base or a variants' */

    /* A resource's file as the project names it ("res/ship.png"); false if it is none. */
    bool resource(UIString *out) const
    {
        if (kind != NODE_FILE || base.empty() || !workspace || !workspace->project()) {
            return false;
        }
        IDEProjectResources::projectName(workspace->project()->dir().cStr(), path.cStr(), out);
        return true;
    }

protected:
    virtual void populate()
    {
        UIDirectoryListing listing;
        int                i;
        if (!listing.read(path.cStr(), NULL, false, false, NULL)) {
            return;
        }
        for (i = 0; i < listing.dirs().count(); i++) {
            add(NODE_FOLDER, listing.dirs().at(i).cStr());
        }
        for (i = 0; i < listing.files().count(); i++) {
            add(NODE_FILE, listing.files().at(i).cStr());
        }
    }

private:
    void add(Kind childKind, const char *name)
    {
        CoreStrBuf full, text;
        Node      *child;
        core_strbuf_init(&full);
        core_strbuf_init(&text);
        core_strbuf_append_cstr(&full, path.cStr());
        core_path_append(&full, core_str_from_cstr(name));
        if (childKind == NODE_FOLDER && skip && skip->find(core_strbuf_cstr(&full)) >= 0) {
            core_strbuf_fini(&full);
            core_strbuf_fini(&text);
            return;
        }
        core_strbuf_append_cstr(&text, name);
        if (childKind == NODE_FILE && main && main->equals(core_strbuf_cstr(&full))) {
            core_strbuf_append_cstr(&text, MAIN_MARK);
        }
        child = new Node(childKind, core_strbuf_cstr(&text), core_strbuf_cstr(&full));
        child->skip = skip;
        child->main = main;
        child->workspace = workspace;
        addChild(child);
        core_strbuf_fini(&full);
        core_strbuf_fini(&text);
    }
};

IDEProjectPanel::Kind IDEProjectPanel::kindOf(const UITreeNode *node)
{
    return node ? static_cast<const Node *>(node)->kind : NODE_NONE;
}

const UIString &IDEProjectPanel::pathOf(const UITreeNode *node)
{
    static const UIString NONE;
    return node ? static_cast<const Node *>(node)->path : NONE;
}

/* ---- Commands -------------------------------------------------------------------- */

struct IDEProjectPanel::Command {
    const char *id;
    const char *label;
    PlatKey     key;
    uint32_t    modifiers;
    void (IDEProjectPanel::*run)();
    bool (IDEProjectPanel::*enabled)() const;
};

#define SCANCODE_KEY(name) PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_##name)

const IDEProjectPanel::Command IDEProjectPanel::COMMANDS[] = {
    { "project.openFile", "&Open", SCANCODE_KEY(RETURN), 0, &IDEProjectPanel::runOpen,
      &IDEProjectPanel::canOpen },
    { "project.newFile", "New &file...", SCANCODE_KEY(INSERT), PLAT_MOD_ALT,
      &IDEProjectPanel::runNewFile, &IDEProjectPanel::canCreate },
    { "project.newFolder", "New fo&lder...", PLAT_KEY_NONE, 0, &IDEProjectPanel::runNewFolder,
      &IDEProjectPanel::canCreate },
    { "project.rename", "&Rename...", SCANCODE_KEY(F6), PLAT_MOD_SHIFT,
      &IDEProjectPanel::runRename, &IDEProjectPanel::canRename },
    { "project.delete", "&Delete...", SCANCODE_KEY(DELETE), 0, &IDEProjectPanel::runDelete,
      &IDEProjectPanel::canRename },
    { "project.setMain", "Set as &main", PLAT_KEY_NONE, 0, &IDEProjectPanel::runSetMain,
      &IDEProjectPanel::canSetMain },
    { "project.addResource", "Add reso&urce...", PLAT_KEY_NONE, 0,
      &IDEProjectPanel::runAddResource, &IDEProjectPanel::canAddResource },
    { "project.properties", "Propert&ies...", SCANCODE_KEY(RETURN), PLAT_MOD_ALT,
      &IDEProjectPanel::runProperties, &IDEProjectPanel::isResource },
    { "project.refresh", "Re&fresh", PLAT_KEY_NONE, 0, &IDEProjectPanel::runRefresh,
      &IDEProjectPanel::hasProject },
    { "project.openFolder", "Open containing fol&der", PLAT_KEY_NONE, 0,
      &IDEProjectPanel::runOpenFolder, &IDEProjectPanel::hasPlace },
};

IDEProjectPanel::IDEProjectPanel(IDEWorkspace *workspace, IDEDocuments *documents,
                                 UICommandTable &commands, UIWidget *dialogsOver)
    : UIDockPanel("project", "&Project", UI_DOCK_LEFT), _workspace(workspace),
      _documents(documents), _previewer(NULL), _dialogsOver(dialogsOver), _tree(new UITreeView()),
      _configs(NULL)
{
    UIBox *body = new UIBox(UI_VERTICAL, UI_SPACING_NONE);
    UIBox *row = new UIBox(UI_HORIZONTAL, UI_SPACING_RELATED);   /* shared out evenly */
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(_lists); i++) {
        _lists[i] = new IDEActiveList(workspace, (IDEProjectList)i);
        row->add(_lists[i], 1);
    }
    _configs = row;
    body->add(row, 0);
    body->add(_tree, 1);
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        /* the shortcuts work while the panel has the focus (focused()); the
         * table shows them in the context menu */
        commands.add(COMMANDS[i].id, COMMANDS[i].label,
                     UIShortcut(COMMANDS[i].key, COMMANDS[i].modifiers), this);
    }
    setShortcut(UIShortcut('1', PLAT_MOD_ALT));
    setContent(body);
    _workspace->addListener(this);
    rebuild();
}

IDEProjectPanel::~IDEProjectPanel()
{
    detach();
}

void IDEProjectPanel::detach()
{
    if (_workspace != NULL) {
        _workspace->removeListener(this);
        _workspace = NULL;
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(_lists); i++) {
        _lists[i]->detach();
    }
}

const IDEProjectPanel::Command *IDEProjectPanel::find(UICommandId id)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        if (id == COMMANDS[i].id) {
            return &COMMANDS[i];
        }
    }
    return NULL;
}

bool IDEProjectPanel::commandEnabled(UICommandId id)
{
    const Command *c = find(id);
    return c && (this->*c->enabled)();
}

void IDEProjectPanel::commandExecute(UICommandId id)
{
    const Command *c = find(id);
    if (c && (this->*c->enabled)()) {
        (this->*c->run)();
    }
}

IDEProjectPanel::Node *IDEProjectPanel::selected() const
{
    return static_cast<Node *>(_tree->selectedNode());
}

bool IDEProjectPanel::focused() const
{
    return _tree->hasFocus();
}

bool IDEProjectPanel::hasProject() const
{
    return _workspace->project() != NULL;
}

bool IDEProjectPanel::canOpen() const
{
    Kind k = kindOf(selected());
    return focused() && (k == NODE_FILE || k == NODE_PROJECT_FILE);
}

/* A node that is a place on the disk: a file, a folder, a directory of the project's. */
bool IDEProjectPanel::hasPlace() const
{
    Kind k = kindOf(selected());
    return focused() && (k == NODE_ROOT || k == NODE_FOLDER || k == NODE_FILE ||
                         k == NODE_PROJECT_FILE || k == NODE_PROJECT);
}

/* VS Code's Open Containing Folder: a file's folder, a folder itself. */
void IDEProjectPanel::runOpenFolder()
{
    Node     *n = selected();
    Kind      k = kindOf(n);
    CoreError err;
    UIString  folder;
    if (k == NODE_FILE || k == NODE_PROJECT_FILE) {
        CoreStr dir = core_path_parent(core_str_from_cstr(n->path.cStr()));
        folder.set(dir.ptr, dir.len);
    } else if (k == NODE_PROJECT) {
        folder = _workspace->project()->dir();
    } else {
        folder = n->path;
    }
    core_error_clear(&err);
    if (plat_shell_open(folder.cStr(), &err) != CORE_STATUS_OK) {
        tell("Open containing folder", err.message);
    }
}

bool IDEProjectPanel::isFile() const
{
    return focused() && kindOf(selected()) == NODE_FILE;
}

bool IDEProjectPanel::canSetMain() const
{
    return isFile() && _workspace->usesMain();
}

/* A resource's file (Properties...). */
bool IDEProjectPanel::isResource() const
{
    UIString file;
    return focused() && selected() && selected()->resource(&file);
}

/* Where Add resource... puts a file, in the resources' folder chosen (on the project or
 * Resources: the first one): that folder (`root`, without its variant's suffix), the
 * variant's suffix it is in (`suffix`, "" none) and the folder chosen under it (`below`,
 * "" none). */
bool IDEProjectPanel::resourceFolder(UIString *root, UIString *suffix, UIString *below) const
{
    const Node       *node = selected();
    const IDEProject *project = _workspace->project();
    UIString          folder;
    root->set("");
    suffix->set("");
    below->set("");
    if (node && !node->base.empty()) {
        if (node->kind == NODE_FILE) {   /* the folder of the resource chosen */
            CoreStr parent = core_path_parent(core_str_from_cstr(node->path.cStr()));
            folder.set(parent.ptr, parent.len);
        }
        *root = node->base;
        if (node->walked.length() > node->base.length()) {   /* res-snes: "snes" */
            suffix->set(node->walked.cStr() + node->base.length() + 1);
        }
        if (folder.length() > node->walked.length()) {
            below->set(folder.cStr() + node->walked.length() + 1);
        }
        return true;
    }
    if (!project || project->resources().count() == 0) {
        return false;
    }
    project->absolute(project->resources().at(0).cStr(), &folder);
    IDEResources::root(folder.cStr(), root);
    return true;
}

bool IDEProjectPanel::canAddResource() const
{
    UIString root, suffix, below;
    Kind     k = kindOf(selected());
    return focused() && (k == NODE_PROJECT || k == NODE_GROUP || !selected()->base.empty()) &&
           resourceFolder(&root, &suffix, &below);
}

bool IDEProjectPanel::canChange() const
{
    Kind k = kindOf(selected());
    return k == NODE_FILE || k == NODE_FOLDER;
}

bool IDEProjectPanel::canCreate() const
{
    Kind k = kindOf(selected());
    return focused() && (k == NODE_ROOT || k == NODE_FOLDER || k == NODE_FILE);
}

void IDEProjectPanel::targetFolder(UIString *out) const
{
    const Node *node = selected();
    out->set("");
    if (node && (node->kind == NODE_ROOT || node->kind == NODE_FOLDER)) {
        *out = node->path;
    } else if (node && node->kind == NODE_FILE) {
        CoreStr parent = core_path_parent(core_str_from_cstr(node->path.cStr()));
        out->set(parent.ptr, parent.len);
    }
}

/* ---- Keys, menu, focus ---------------------------------------------------------- */

bool IDEProjectPanel::onNotify(const UINotification &n)
{
    if (n.source == _tree && n.kind == UI_NOTIFY_ACTIVATED && canOpen()) {
        runOpen();
        return true;
    }
    return UIDockPanel::onNotify(n);   /* a folder: the tree opens or closes it */
}

/* The panel's keys (shown in its context menu) reach it before the
 * command table, so they never act elsewhere. */
bool IDEProjectPanel::onKey(const UIKeyEvent &e)
{
    size_t i;
    for (i = 1; i < CORE_ARRAY_COUNT(COMMANDS); i++) {   /* Enter is the tree's */
        const Command &c = COMMANDS[i];
        if (c.key != PLAT_KEY_NONE && e.key == c.key &&
            (e.modifiers & (PLAT_MOD_SHIFT | PLAT_MOD_CTRL | PLAT_MOD_ALT)) == c.modifiers) {
            if ((this->*c.enabled)()) {
                (this->*c.run)();
            }
            return true;
        }
    }
    return UIDockPanel::onKey(e);
}

bool IDEProjectPanel::onContextMenu(int x, int y, bool keyboard)
{
    UIMenu *menu;
    CORE_UNUSED(keyboard);
    if (!hasProject()) {
        return false;
    }
    menu = new UIMenu("");
    menu->addCommand("project.openFile");
    menu->addSeparator();
    menu->addCommand("project.newFile");
    menu->addCommand("project.newFolder");
    menu->addCommand("project.rename");
    menu->addCommand("project.delete");
    menu->addSeparator();
    if (_workspace->usesMain()) {   /* the others build every source */
        menu->addCommand("project.setMain");
        menu->addSeparator();
    }
    menu->addCommand("project.addResource");
    menu->addCommand("project.properties");
    menu->addSeparator();
    menu->addCommand("project.openFolder");
    menu->addCommand("project.refresh");
    if (kindOf(selected()) == NODE_PROJECT) {   /* the project itself: the Project menu's */
        menu->addSeparator();
        menu->addCommand("project.settings");
        menu->addCommand("project.close");
    }
    return UIPopupMenu::show(this, menu, UIPoint(x, y));
}

void IDEProjectPanel::onFocusWithinChanged(bool inside)
{
    UIDockPanel::onFocusWithinChanged(inside);
    if (inside && hasProject()) {
        refresh();
    }
}

void IDEProjectPanel::workspaceChanged(IDEWorkspace &workspace, unsigned what)
{
    CORE_UNUSED(workspace);
    if (what & IDE_WORKSPACE_PROJECT) {
        rebuild();
    } else {
        refresh();
    }
}

/* ---- The tree ---------------------------------------------------------------------- */

/* The row of the lists (IDEActiveList fills them): none without a project. */
void IDEProjectPanel::showConfigs()
{
    _configs->setVisible(_workspace->project() != NULL);
    _configs->parent()->layout();
}

/* The tree of the project as it is now, its folders closed. */
void IDEProjectPanel::rebuild()
{
    static const char *const GROUPS[] = { "Sources", "Resources" };
    const IDEProject *project = _workspace->project();
    CoreStrBuf        text;
    Node             *top;
    UIString          path;
    int               g, i;

    _tree->clear();
    _skip.clear();
    _main.set("");
    showConfigs();
    if (!project) {
        _tree->root()->addChild(new Node(NODE_NONE, "No project open", ""));
        return;
    }
    project->absolute("build", &path);
    _skip.add(path.cStr());
    project->absolute(project->dist().cStr(), &path);
    _skip.add(path.cStr());
    if (!project->main().empty() && _workspace->usesMain()) {
        project->absolute(project->main().cStr(), &_main);
    }
    core_strbuf_init(&text);
    core_strbuf_append_fmt(&text, "%s (%s)%s", project->name(),
                           IDEToolchains::platformName(_workspace->platform()),
                           _workspace->trusted() ? "" : " [safe mode]");   /* D-114 */
    top = new Node(NODE_PROJECT, core_strbuf_cstr(&text), project->dir().cStr());
    _tree->root()->addChild(top);
    for (g = 0; g < 2; g++) {
        Node *group = new Node(NODE_GROUP, GROUPS[g], "");
        group->workspace = _workspace;
        top->addChild(group);
        for (i = 0; g == 0 && i < project->sources().count(); i++) {
            const char  *written = project->sources().at(i).cStr();
            PlatFileInfo info;
            Node        *root;
            project->absolute(written, &path);
            core_strbuf_clear(&text);
            core_strbuf_append_cstr(&text, strncmp(written, "./", 2) == 0 && written[2]
                                               ? written + 2 : written);
            /* a source folder that is not there is told */
            if (plat_file_info(path.cStr(), &info, NULL) != CORE_STATUS_OK || !info.is_dir) {
                core_strbuf_append_cstr(&text, " (missing)");
            }
            root = new Node(NODE_ROOT, core_strbuf_cstr(&text), path.cStr());
            root->skip = &_skip;
            root->main = &_main;
            group->addChild(root);
        }
        if (g == 1) {
            addResources(group);
        }
        group->setExpanded(true);
    }
    core_strbuf_fini(&text);
    top->addChild(new Node(NODE_PROJECT_FILE, IDEProject::FILE_NAME, project->file().cStr()));
    top->setExpanded(true);
}

/* A resource of the Android view: its path below its folder ("enemy1/icon.png"), its files
 * (absolute), the folder each is under and the one it stands for, and each one's variant's
 * suffix ("" the base's). */
struct IDEProjectPanel::Resource {
    UIString     below;
    UIStringList files, walked, roots, suffixes;
};

/* The Resources group as Android Studio's "Android" view (D-156): a node each kind there is,
 * each resource once under it by its path below its folder, its variants under it
 * (the targets' platforms', res-snes, then the targets', res-pal). */
void IDEProjectPanel::addResources(Node *group)
{
    const IDEProject *project = _workspace->project();
    const char       *dir = project->dir().cStr();
    int               active = _workspace->active(IDE_LIST_TARGET);
    UIStringList      suffixes, some;
    CoreArray         found;   /* Resource*, in the order they are found */
    UIString          why;
    int               t, v, i, k;
    size_t            r;

    core_array_init(&found, sizeof(Resource *));
    suffixes.add("");
    for (t = 0; t < project->count(IDE_LIST_TARGET); t++) {   /* the platforms' first */
        IDEProjectResources::variants(*project, t, &some);
        if (suffixes.find(some.at(0).cStr()) < 0) {
            suffixes.add(some.at(0).cStr());
        }
    }
    for (t = 0; t < project->count(IDE_LIST_TARGET); t++) {
        if (suffixes.find(project->name(IDE_LIST_TARGET, t)) < 0) {
            suffixes.add(project->name(IDE_LIST_TARGET, t));
        }
    }
    for (v = 0; v < suffixes.count(); v++) {   /* the base's, then each variant's own */
        IDEResources files;
        UIStringList one;
        one.add(suffixes.at(v).cStr());
        files.expand(dir, project->resources(), &why, v > 0 ? &one : NULL);
        for (i = 0; i < files.count(); i++) {
            Resource *res = NULL;
            if (v > 0 && files.walkedRoot(i).equals(files.root(i).cStr())) {
                continue;   /* the base's, found already */
            }
            for (r = 0; r < found.count && !res; r++) {
                Resource *at = *CORE_ARRAY_AT(&found, Resource *, r);
                res = at->below.equals(files.to(i).cStr()) ? at : NULL;
            }
            if (!res) {
                res = new Resource;
                res->below = files.to(i);
                core_array_append(&found, &res);
            }
            res->files.add(files.from(i).cStr());
            res->walked.add(files.walkedRoot(i).cStr());
            res->roots.add(files.root(i).cStr());
            res->suffixes.add(suffixes.at(v).cStr());
        }
    }
    for (k = 0; k < IDE_RESOURCE_KIND_COUNT; k++) {
        Node *kind = NULL;
        for (r = 0; r < found.count; r++) {
            Resource  *res = *CORE_ARRAY_AT(&found, Resource *, r);
            CoreStrBuf text;
            UIString   file, program;
            Node      *node;
            if (IDEProjectResources::kindOf(res->below.cStr()) != (IDEResourceKind)k) {
                continue;
            }
            if (!kind) {
                kind = new Node(NODE_KIND, IDEProjectResources::kindLabel((IDEResourceKind)k),
                                "");
                kind->workspace = _workspace;
                kind->base = res->roots.at(0);
                kind->walked = kind->base;
                group->addChild(kind);
            }
            /* its name for the active target: the file it takes there */
            IDEProjectResources::projectName(dir, res->files.at(0).cStr(), &file);
            for (i = res->files.count() - 1; i > 0; i--) {
                UIStringList own;
                IDEProjectResources::variants(*project, active, &own);
                if (own.find(res->suffixes.at(i).cStr()) >= 0) {
                    IDEProjectResources::projectName(dir, res->files.at(i).cStr(), &file);
                    break;
                }
            }
            IDEProjectResources::nameOf(*project, active, file.cStr(), res->below.cStr(),
                                        &program);
            core_strbuf_init(&text);
            core_strbuf_append_fmt(&text, "%s (%s)", res->below.cStr(), program.cStr());
            if (res->files.count() == 1 && res->suffixes.at(0).empty()) {
                node = new Node(NODE_FILE, core_strbuf_cstr(&text), res->files.at(0).cStr());
            } else {
                node = new Node(NODE_RESOURCE, core_strbuf_cstr(&text), "");
                for (i = 0; i < res->files.count(); i++) {
                    Node *variant;
                    core_strbuf_clear(&text);
                    core_strbuf_append_cstr(&text, res->below.cStr());
                    if (!res->suffixes.at(i).empty()) {
                        core_strbuf_append_fmt(&text, " (%s)", res->suffixes.at(i).cStr());
                    }
                    variant = new Node(NODE_FILE, core_strbuf_cstr(&text),
                                       res->files.at(i).cStr());
                    variant->workspace = _workspace;
                    variant->base = res->roots.at(i);
                    variant->walked = res->walked.at(i);
                    node->addChild(variant);
                }
            }
            core_strbuf_fini(&text);
            node->workspace = _workspace;
            node->base = res->roots.at(0);
            node->walked = res->walked.at(0);
            kind->addChild(node);
        }
    }
    for (r = 0; r < found.count; r++) {
        delete *CORE_ARRAY_AT(&found, Resource *, r);
    }
    core_array_fini(&found);
}

/* What names a node across rebuilds: its path, or its kind and text. */
void IDEProjectPanel::keyOf(const UITreeNode *node, UIString *out)
{
    const Node *n = static_cast<const Node *>(node);
    if (!n->path.empty() && n->kind != NODE_PROJECT) {
        *out = n->path;
    } else {
        CoreStrBuf key;
        core_strbuf_init(&key);
        core_strbuf_append_fmt(&key, "#%d %s", (int)n->kind,
                               n->kind == NODE_GROUP || n->kind == NODE_KIND ||
                                       n->kind == NODE_RESOURCE
                                   ? n->text().cStr()
                                   : "");
        out->set(core_strbuf_cstr(&key));
        core_strbuf_fini(&key);
    }
}

void IDEProjectPanel::collectOpen(const UITreeNode *node, UIStringList *open)
{
    int i;
    for (i = 0; i < node->childCount(); i++) {
        const UITreeNode *child = node->child(i);
        if (child->expanded()) {
            UIString key;
            keyOf(child, &key);
            open->add(key.cStr());
            collectOpen(child, open);
        }
    }
}

void IDEProjectPanel::reopen(UITreeNode *node, const UIStringList &open, const char *chosen,
                             UITreeNode **found)
{
    int i;
    for (i = 0; i < node->childCount(); i++) {
        UITreeNode *child = node->child(i);
        UIString    key;
        keyOf(child, &key);
        if (key.equals(chosen)) {
            *found = child;
        }
        if (child->expandable()) {
            child->setExpanded(open.find(key.cStr()) >= 0);
        }
        if (child->expanded()) {
            reopen(child, open, chosen, found);
        }
    }
}

void IDEProjectPanel::refresh()
{
    UIStringList open;
    UIString     chosen;
    UITreeNode  *found = NULL;
    int          scrolled = _tree->scroller().position();
    if (!hasProject() || kindOf(_tree->root()->childCount() > 0 ? _tree->root()->child(0)
                                                                 : NULL) != NODE_PROJECT) {
        rebuild();
        return;
    }
    collectOpen(_tree->root(), &open);
    if (selected()) {
        keyOf(selected(), &chosen);
    }
    rebuild();
    reopen(_tree->root(), open, chosen.cStr(), &found);
    _tree->setSelectedNode(found);
    /* The rows stay where they were: a click that gave the panel the focus (which
     * refreshes it) lands on the row it was on. */
    _tree->scroller().jumpTo(scrolled);
}

/* Opens the folders on the way to `path` under `node`. */
bool IDEProjectPanel::descend(UITreeNode *node, const char *path, UITreeNode **found)
{
    size_t n = strlen(path);
    int    i;
    for (i = 0; i < node->childCount(); i++) {
        UITreeNode     *child = node->child(i);
        const UIString &at = pathOf(child);
        Kind            kind = kindOf(child);
        if (at.equals(path) && kind != NODE_PROJECT) {
            *found = child;
            return true;
        }
        if (kind == NODE_PROJECT || kind == NODE_GROUP || kind == NODE_KIND ||
            kind == NODE_RESOURCE ||
            ((kind == NODE_ROOT || kind == NODE_FOLDER) && at.length() < n &&
             strncmp(path, at.cStr(), at.length()) == 0 &&
             core_path_is_separator(path[at.length()]))) {
            bool was = child->expanded();
            child->setExpanded(true);
            if (descend(child, path, found)) {
                return true;
            }
            child->setExpanded(was);
        }
    }
    return false;
}

bool IDEProjectPanel::reveal(const char *path)
{
    UITreeNode *found = NULL;
    if (!descend(_tree->root(), path, &found)) {
        return false;
    }
    _tree->setSelectedNode(found);
    return true;
}

/* ---- What the commands do ------------------------------------------------------ */

bool IDEProjectPanel::askName(const char *title, const char *label, const char *text,
                              UIString *out)
{
    UIInputDialog ask(title, label, text, NAME_CHARS, NAME_MAX);
    if (ask.exec(_dialogsOver) != UI_COMMAND_OK || ask.text().empty()) {
        return false;
    }
    *out = ask.text();
    return true;
}

bool IDEProjectPanel::confirm(const char *title, const char *text)
{
    return UIMessageBox::show(_dialogsOver, title, text, UI_MESSAGE_YES_NO) == UI_COMMAND_YES;
}

void IDEProjectPanel::tell(const char *title, const char *text)
{
    UIMessageBox::show(_dialogsOver, title, text, UI_MESSAGE_OK);
}

bool IDEProjectPanel::newPath(const char *title, const char *name, const char *dir,
                              UIString *path)
{
    char         text[TEXT_MAX];
    CoreStrBuf   full;
    PlatFileInfo info;
    const char  *c;

    for (c = name; *c; c++) {
        if (core_path_is_separator(*c) || *c == ':') {
            snprintf(text, sizeof text, "\"%s\" is not a name: it has '%c'", name, *c);
            tell(title, text);
            return false;
        }
    }
    if (strcmp(name, ".") == 0 || strcmp(name, "..") == 0) {
        snprintf(text, sizeof text, "\"%s\" is not a name", name);
        tell(title, text);
        return false;
    }
    core_strbuf_init(&full);
    core_strbuf_append_cstr(&full, dir);
    core_path_append(&full, core_str_from_cstr(name));
    path->set(core_strbuf_cstr(&full));
    core_strbuf_fini(&full);
    if (plat_file_info(path->cStr(), &info, NULL) == CORE_STATUS_OK) {
        snprintf(text, sizeof text, "%s already has %s", dir, name);
        tell(title, text);
        return false;
    }
    return true;
}

/* Files were added, renamed or removed: everyone who shows them hears. */
void IDEProjectPanel::changedFiles()
{
    _workspace->changed(IDE_WORKSPACE_FILES);   /* the panel refreshes too */
}

void IDEProjectPanel::runOpen()
{
    _documents->open(selected()->path.cStr());
}

void IDEProjectPanel::runNewFile()
{
    UIString  dir, name, path;
    CoreError err;
    targetFolder(&dir);
    if (!askName("New file", "File &name:", "", &name) ||
        !newPath("New file", name.cStr(), dir.cStr(), &path)) {
        return;
    }
    core_error_clear(&err);
    if (plat_file_write_atomic(path.cStr(), "", 0, &err) != CORE_STATUS_OK) {
        tell("New file", err.message);
        return;
    }
    changedFiles();
    reveal(path.cStr());
    _documents->open(path.cStr());
}

void IDEProjectPanel::runNewFolder()
{
    UIString  dir, name, path;
    CoreError err;
    targetFolder(&dir);
    if (!askName("New folder", "Folder &name:", "", &name) ||
        !newPath("New folder", name.cStr(), dir.cStr(), &path)) {
        return;
    }
    core_error_clear(&err);
    if (plat_dir_create(path.cStr(), &err) != CORE_STATUS_OK) {
        tell("New folder", err.message);
        return;
    }
    changedFiles();
    reveal(path.cStr());
}

void IDEProjectPanel::runRename()
{
    UIString   from = selected()->path, name, to, main;
    CoreStr    parent = core_path_parent(core_str_from_cstr(from.cStr()));
    CoreStr    old = core_path_filename(core_str_from_cstr(from.cStr()));
    UIString   dir(parent.ptr, parent.len), oldName(old.ptr, old.len);
    IDEProject *project = _workspace->project();
    CoreError  err;

    if (!askName("Rename", "New &name:", oldName.cStr(), &name) || name.equals(oldName.cStr()) ||
        !newPath("Rename", name.cStr(), dir.cStr(), &to)) {
        return;
    }
    core_error_clear(&err);
    if (plat_file_rename(from.cStr(), to.cStr(), &err) != CORE_STATUS_OK) {
        tell("Rename", err.message);
        return;
    }
    _documents->filesMoved(from.cStr(), to.cStr());
    moveProperties(selected(), to.cStr(), "Rename");
    project->absolute(project->main().cStr(), &main);
    if (!project->main().empty() && main.equals(from.cStr())) {
        /* the main file keeps being the main one */
        UIString written(project->main());
        CoreStr  base = core_path_parent(core_str_from_cstr(written.cStr()));
        CoreStrBuf moved;
        core_strbuf_init(&moved);
        core_strbuf_append_str(&moved, base);
        core_path_append(&moved, core_str_from_cstr(name.cStr()));
        project->setMain(core_strbuf_cstr(&moved));
        core_strbuf_fini(&moved);
        if (!_workspace->save(&err)) {
            tell("Rename", err.message);
        }
    }
    changedFiles();
    reveal(to.cStr());
}

void IDEProjectPanel::runDelete()
{
    const Node *node = selected();
    UIString    path = node->path;
    CoreStr     name = core_path_filename(core_str_from_cstr(path.cStr()));
    bool        folder = node->kind == NODE_FOLDER;
    char        text[TEXT_MAX];
    CoreError   err;
    CoreStatus  status;

    snprintf(text, sizeof text, "Delete %s%.*s%s?%s", folder ? "the folder " : "",
             (int)name.len, name.ptr, folder ? " and everything in it" : "",
             _documents->hasChangesUnder(path.cStr())
                 ? " Its open documents close and their changes are lost."
                 : "");
    if (!confirm("Delete", text)) {
        return;
    }
    core_error_clear(&err);
    status = folder ? plat_dir_remove_tree(path.cStr(), &err)
                    : plat_file_remove(path.cStr(), &err);
    if (status != CORE_STATUS_OK) {
        tell("Delete", err.message);
        changedFiles();   /* some of a folder may be gone */
        return;
    }
    _documents->filesRemoved(path.cStr());
    moveProperties(node, NULL, "Delete");
    changedFiles();
}

bool IDEProjectPanel::askResource(IDEAddResourceDialog &dialog)
{
    return dialog.exec(_dialogsOver) == UI_COMMAND_OK;
}

bool IDEProjectPanel::editProperties(IDEResourcePropertiesDialog &dialog)
{
    return dialog.exec(_dialogsOver) == UI_COMMAND_OK;
}

/* A file copied into the folder of whose it is (res/, res-snes/, res-pal/) and the folder
 * chosen in it, made when it is not there. */
void IDEProjectPanel::runAddResource()
{
    UIString   root, suffix, below, from, to;
    CoreStrBuf dir;
    CoreError  err;
    char      *data = NULL;
    size_t     size = 0;
    CoreStr    name;

    if (!resourceFolder(&root, &suffix, &below)) {
        return;
    }
    IDEAddResourceDialog dialog(*_workspace->project(), _workspace->active(IDE_LIST_TARGET),
                                suffix.cStr());
    if (!askResource(dialog)) {
        return;
    }
    dialog.suffix(&suffix);
    from = dialog.fileField()->text();
    core_strbuf_init(&dir);
    core_strbuf_append_cstr(&dir, root.cStr());
    if (!suffix.empty()) {
        core_strbuf_append_fmt(&dir, "-%s", suffix.cStr());
    }
    if (!below.empty()) {
        core_path_append(&dir, core_str_from_cstr(below.cStr()));
    }
    name = core_path_filename(core_str_from_cstr(from.cStr()));
    if (newPath("Add resource", UIString(name.ptr, name.len).cStr(), dir.data, &to)) {
        core_error_clear(&err);
        if (plat_dir_create_all(dir.data, &err) != CORE_STATUS_OK ||
            plat_file_read_all(from.cStr(), &data, &size, &err) != CORE_STATUS_OK ||
            plat_file_write_atomic(to.cStr(), data, size, &err) != CORE_STATUS_OK) {
            tell("Add resource", err.message);
        }
        core_free(data);
        changedFiles();
        reveal(to.cStr());
    }
    core_strbuf_fini(&dir);
}

void IDEProjectPanel::runProperties()
{
    IDEProject  *project = _workspace->project();
    const Node  *node = selected();
    UIString     file;
    CoreError    err;
    node->resource(&file);
    IDEResourcePropertiesDialog dialog(*project, file.cStr(), node->path.cStr(),
                                       _workspace->active(IDE_LIST_TARGET), _previewer);
    if (!editProperties(dialog)) {
        return;
    }
    project->assign(dialog.edited());
    core_error_clear(&err);
    if (!_workspace->save(&err)) {
        tell("Properties", err.message);
    }
    refresh();   /* the names may have changed */
}

/* A resource's properties follow its file (or folder) renamed or deleted (`to` NULL); the
 * project is written when they did. */
void IDEProjectPanel::moveProperties(const Node *node, const char *to, const char *title)
{
    UIString     file, toFile;
    IDEProject  *project = _workspace->project();
    CoreError    err;
    if (!node->resource(&file)) {
        return;
    }
    if (to) {
        CoreStr inside = core_path_inside(core_str_from_cstr(to),
                                          core_str_from_cstr(project->dir().cStr()));
        toFile.set(inside.ptr, inside.len);
    }
    core_error_clear(&err);
    if (project->moveResources(file.cStr(), to ? toFile.cStr() : NULL) &&
        !_workspace->save(&err)) {
        tell(title, err.message);
    }
}

void IDEProjectPanel::runSetMain()
{
    IDEProject *project = _workspace->project();
    const char *path = selected()->path.cStr();
    size_t      n = project->dir().length();
    CoreStrBuf  written;
    CoreError   err;

    core_strbuf_init(&written);
    if (strncmp(path, project->dir().cStr(), n) == 0 && core_path_is_separator(path[n])) {
        core_strbuf_append_fmt(&written, ".%s", path + n);   /* "./src/main.asm" */
    } else {
        core_strbuf_append_cstr(&written, path);
    }
    project->setMain(core_strbuf_cstr(&written));
    core_strbuf_fini(&written);
    core_error_clear(&err);
    if (!_workspace->save(&err)) {
        tell("Set as main", err.message);
    }
}
