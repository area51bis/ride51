#include "ide/workspace/IDEProjectManager.h"

#include "core/path.h"
#include "plat/fs.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIMessageBox.h"

#include <stdio.h>
#include <string.h>

/* The commands that make an entry of a list the active one, by IDEProjectList, and their
 * submenus. */
static const struct {
    const char *prefix;
    const char *menu;
} LIST_MENUS[IDE_LIST_COUNT] = {
    { "project.buildConfig.", "&Build configuration" },
    { "project.target.", "&Target" },
    { "project.runConfig.", "&Run configuration" },
};
static const char NO_PROJECT[] = "project.none";   /* the submenus' entry without a project */
static const char NO_RECENT[] = "project.noRecent";   /* Recent projects' without one */
static const char RECENT[] = "project.recent.";       /* + a recent project's file */

struct IDEProjectManager::Command {
    const char *id;
    const char *label;
    PlatKey     key;
    uint32_t    modifiers;
    void (IDEProjectManager::*run)();
    bool (IDEProjectManager::*enabled)() const;
};

const IDEProjectManager::Command IDEProjectManager::COMMANDS[] = {
    { "project.new", "&New project...", PLAT_KEY_NONE, 0, &IDEProjectManager::runNew,
      &IDEProjectManager::always },
    { "project.open", "&Open project...", 'o', PLAT_MOD_CTRL | PLAT_MOD_SHIFT,
      &IDEProjectManager::runOpen, &IDEProjectManager::always },
    { "project.close", "Clos&e project", PLAT_KEY_NONE, 0, &IDEProjectManager::runClose,
      &IDEProjectManager::hasProject },
    { "project.settings", "Project &settings...", PLAT_KEY_NONE, 0,
      &IDEProjectManager::runSettings, &IDEProjectManager::hasProject },
    { "project.trust", "&Trust project", PLAT_KEY_NONE, 0, &IDEProjectManager::runTrust,
      &IDEProjectManager::canTrust },
    /* IntelliJ's Select In ▸ Project View */
    { "project.selectIn", "Select in pro&ject view", PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_F1),
      PLAT_MOD_ALT, &IDEProjectManager::runSelectIn, &IDEProjectManager::canSelectIn },
};

IDEProjectManager::IDEProjectManager(IDEWorkspace *workspace, IDEDocuments *documents,
                                     UIDockArea *dock, UICommandTable &commands)
    : _workspace(workspace), _documents(documents), _dock(dock), _commands(commands),
      _panel(new IDEProjectPanel(workspace, documents, commands, dock)), _recentMenu(NULL),
      _runList(NULL)
{
    size_t i;
    for (i = 0; i < IDE_LIST_COUNT; i++) {
        _listMenus[i] = NULL;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        commands.add(COMMANDS[i].id, COMMANDS[i].label,
                     UIShortcut(COMMANDS[i].key, COMMANDS[i].modifiers), this);
    }
    commands.add(NO_PROJECT, "No project open", UIShortcut(), this);
    commands.add(NO_RECENT, "No recent projects", UIShortcut(), this);
    commands.setIcon("project.settings", UI_ICON_SETTINGS);
    _dock->addPanel(_panel);
    _workspace->addListener(this);
}

IDEProjectManager::~IDEProjectManager()
{
    _panel->detach();   /* the dock destroys it, after the workspace is gone */
    if (_runList != NULL) {   /* the toolbar's: the root destroys it later */
        _runList->detach();
    }
    _workspace->removeListener(this);
}

const IDEProjectManager::Command *IDEProjectManager::find(UICommandId id)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        if (id == COMMANDS[i].id) {
            return &COMMANDS[i];
        }
    }
    return NULL;
}

int IDEProjectManager::entryOf(UICommandId id, IDEProjectList *list) const
{
    const IDEProject *project = _workspace->project();
    const char       *text = id.text();
    int               l;
    for (l = 0; project && l < IDE_LIST_COUNT; l++) {
        size_t n = strlen(LIST_MENUS[l].prefix);
        if (strncmp(text, LIST_MENUS[l].prefix, n) == 0) {
            *list = (IDEProjectList)l;
            return project->find(*list, text + n);
        }
    }
    return -1;
}

const char *IDEProjectManager::recentFile(UICommandId id)
{
    size_t n = sizeof RECENT - 1;
    return strncmp(id.text(), RECENT, n) == 0 ? id.text() + n : "";
}

bool IDEProjectManager::commandEnabled(UICommandId id)
{
    const Command *c = find(id);
    IDEProjectList list;
    return c ? (this->*c->enabled)() : recentFile(id)[0] != '\0' || entryOf(id, &list) >= 0;
}

bool IDEProjectManager::commandChecked(UICommandId id)
{
    IDEProjectList list;
    int            index = entryOf(id, &list);
    return index >= 0 && index == _workspace->active(list);
}

void IDEProjectManager::commandExecute(UICommandId id)
{
    const Command *c = find(id);
    IDEProjectList list;
    int            index;
    if (c) {
        if ((this->*c->enabled)()) {
            (this->*c->run)();
        }
        return;
    }
    if (recentFile(id)[0] != '\0') {
        UIString file(recentFile(id));   /* the commands may be made again meanwhile */
        openProject(file.cStr());
        return;
    }
    index = entryOf(id, &list);
    if (index >= 0) {
        _workspace->setActive(list, index);
    }
}

/* ---- The menu ---------------------------------------------------------------- */

UIMenu *IDEProjectManager::createMenu(const char *label)
{
    UIMenu *menu = new UIMenu(label);
    int     l;
    for (l = 0; l < IDE_LIST_COUNT; l++) {
        _listMenus[l] = new UIMenu(LIST_MENUS[l].menu);
        menu->addSubmenu(_listMenus[l]);
    }
    menu->addSeparator();
    menu->addCommand("project.settings");
    menu->addCommand("project.trust");
    fillMenus();
    return menu;
}

/* The submenus hold the project's entries of their lists; their commands are made the
 * first time a name is seen and stay (a later project may have it). */
void IDEProjectManager::fillMenus()
{
    const IDEProject *project = _workspace->project();
    CoreStrBuf        id;
    int               l, i;

    if (!_listMenus[0]) {
        return;
    }
    core_strbuf_init(&id);
    for (l = 0; l < IDE_LIST_COUNT; l++) {
        IDEProjectList list = (IDEProjectList)l;
        int            n = project ? project->count(list) : 0;
        _listMenus[l]->clear();
        if (n == 0) {
            _listMenus[l]->addCommand(NO_PROJECT);
        }
        for (i = 0; i < n; i++) {
            const char *name = project->name(list, i);
            UICommandId command;
            core_strbuf_clear(&id);
            core_strbuf_append_fmt(&id, "%s%s", LIST_MENUS[l].prefix, name);
            command = core_strbuf_cstr(&id);
            if (!_commands.exists(command)) {
                command = _commands.add(command, name, UIShortcut(), this);
            } else {
                command = _commands.setHandler(command, this);
            }
            _listMenus[l]->addCommand(command);
        }
    }
    core_strbuf_fini(&id);
}

UIMenu *IDEProjectManager::createRecentMenu(const char *label)
{
    _recentMenu = new UIMenu(label);
    fillRecent();
    return _recentMenu;
}

void IDEProjectManager::setRecentFile(const char *path)
{
    _recent.setFile(path);
    fillRecent();
}

/* A recent project's label: "name (folder)", its '&' literal. */
static void recentLabel(const UIString &file, CoreStrBuf *out)
{
    CoreStr  dir = core_path_parent(core_str_make(file.cStr(), file.length()));
    CoreStr  name = core_path_filename(dir);
    UIString part;
    part.set(name.ptr, name.len);
    UIHotkeyLabel::appendEscaped(part.cStr(), out);
    core_strbuf_append_cstr(out, " (");
    part.set(dir.ptr, dir.len);
    UIHotkeyLabel::appendEscaped(part.cStr(), out);
    core_strbuf_append_cstr(out, ")");
}

/* Each recent project on the disk, but the open one, as its command, made the first time it
 * is listed. */
void IDEProjectManager::addRecent(UIMenu *menu)
{
    const IDEProject *open = _workspace->project();
    CoreStrBuf        id, label;
    int               added = 0;

    core_strbuf_init(&id);
    core_strbuf_init(&label);
    for (int i = 0; i < _recent.count(); i++) {
        const UIString &file = _recent.at(i);
        if ((open != NULL && open->file().equals(file.cStr())) || !_recent.exists(i)) {
            continue;
        }
        core_strbuf_clear(&id);
        core_strbuf_append_fmt(&id, "%s%s", RECENT, file.cStr());
        UICommandId command = core_strbuf_cstr(&id);
        if (_commands.exists(command)) {   /* the table's copy: the menu keeps the id */
            command = _commands.setHandler(command, this);
        } else {
            core_strbuf_clear(&label);
            recentLabel(file, &label);
            command = _commands.add(command, core_strbuf_cstr(&label), UIShortcut(), this);
        }
        menu->addCommand(command);
        added++;
    }
    if (added == 0) {
        menu->addCommand(NO_RECENT);
    }
    core_strbuf_fini(&label);
    core_strbuf_fini(&id);
}

void IDEProjectManager::fillRecent()
{
    if (_recentMenu != NULL) {
        _recentMenu->clear();
        addRecent(_recentMenu);
    }
}

UIWidget *IDEProjectManager::createRunList()
{
    _runList = new IDEActiveList(_workspace, IDE_LIST_RUN);
    return _runList;
}

void IDEProjectManager::workspaceChanged(IDEWorkspace &workspace, unsigned what)
{
    CORE_UNUSED(workspace);
    if (what & IDE_WORKSPACE_PROJECT) {
        if (_workspace->project() != NULL) {
            _recent.add(_workspace->project()->file().cStr());
        }
        fillRecent();
    }
    if (_workspace->trusted() && (what & (IDE_WORKSPACE_PROJECT | IDE_WORKSPACE_TRUST))) {
        _trusted.add(_workspace->project()->dir().cStr());   /* trusted from now on */
    }
    if (what & (IDE_WORKSPACE_PROJECT | IDE_WORKSPACE_CONTENTS)) {
        fillMenus();
        _documents->applySettings();   /* the project's code style */
    }
}

/* ---- What the commands do ------------------------------------------------------- */

void IDEProjectManager::tell(const char *title, const char *text)
{
    UIMessageBox::show(_dock, title, text, UI_MESSAGE_OK);
}

/* The documents open close when a project opens or closes (IntelliJ's: they are the project's
 * window's), asking about their changes; false when the user cancelled. */
bool IDEProjectManager::closeDocuments()
{
    return _documents->closeAll();
}

IDEProjectManager::TrustAnswer IDEProjectManager::askTrust(const char *file)
{
    static const char *const LABELS[] = { "&Trust project", "&Preview in safe mode",
                                          "&Don't open" };
    CoreStr dir = core_path_parent(core_str_from_cstr(file));
    char    text[1024];
    snprintf(text, sizeof text,
             "%.*s may run code of its own: building it runs its tools, and its Z51 files' "
             "external commands run as they are opened. Trust it only if you know where it "
             "comes from. In safe mode it opens only to be read: nothing of it runs until it "
             "is trusted.",
             (int)dir.len, dir.ptr);
    UICommandId answer = UIMessageBox::show(_dock, "Trust and open project?", text,
                                            UI_MESSAGE_YES_NO_CANCEL, LABELS);
    return answer == UI_COMMAND_YES ? TRUST_PROJECT
           : answer == UI_COMMAND_NO ? SAFE_MODE
                                     : DONT_OPEN;
}

bool IDEProjectManager::openProject(const char *file)
{
    CoreError err;
    CoreStr   dir = core_path_parent(core_str_from_cstr(file));
    UIString  folder;
    bool      trusted;
    folder.set(dir.ptr, dir.len);
    trusted = _trusted.trusts(folder.cStr());
    if (!trusted) {
        PlatFileInfo info;
        TrustAnswer  answer;
        if (plat_file_info(file, &info, NULL) == CORE_STATUS_OK && !info.is_dir) {
            answer = askTrust(file);   /* (a file not there: only told) */
            if (answer == DONT_OPEN) {
                return false;
            }
            trusted = answer == TRUST_PROJECT;
        }
    }
    core_error_clear(&err);
    if (!closeDocuments()) {
        return false;
    }
    if (!_workspace->open(file, &err, trusted)) {
        tell("Open project", err.message);
        return false;
    }
    _dock->revealPanel(_panel);
    return true;
}

bool IDEProjectManager::chooseProject(UIString *file)
{
    UIFileDialog dialog(UIFileDialog::MODE_OPEN, "Open project");   /* where the last chose */
    dialog.addFilter("RIDE51 projects", IDEProject::FILE_NAME);
    dialog.markFolders(IDEProject::FILE_NAME, UI_ICON_PROJECT);   /* Android Studio's */
    dialog.addFilter("All files", "*");
    if (dialog.exec(_dock) != UI_COMMAND_OK) {
        return false;
    }
    *file = dialog.path();
    return true;
}

void IDEProjectManager::runOpen()
{
    UIString     file;
    PlatFileInfo info;
    if (!chooseProject(&file)) {
        return;
    }
    if (plat_file_info(file.cStr(), &info, NULL) == CORE_STATUS_OK && info.is_dir) {
        /* a project's directory: its file */
        CoreStrBuf inside;
        core_strbuf_init(&inside);
        core_strbuf_append_cstr(&inside, file.cStr());
        core_path_append(&inside, core_str_from_cstr(IDEProject::FILE_NAME));
        file.set(core_strbuf_cstr(&inside));
        core_strbuf_fini(&inside);
    }
    openProject(file.cStr());
}

bool IDEProjectManager::askNewProject(IDENewProjectSpec *spec)
{
    UIString location(_lastLocation);
    if (location.empty() && _workspace->project()) {
        CoreStr parent = core_path_parent(core_str_from_cstr(_workspace->project()->dir().cStr()));
        location.set(parent.ptr, parent.len);
    }
    if (location.empty()) {
        /* only offered: the user chooses where the project goes */
        CoreStrBuf dir;
        core_strbuf_init(&dir);
        if (plat_user_dir(PLAT_USER_DIR_DOCUMENTS, &dir, NULL) == CORE_STATUS_OK ||
            plat_user_dir(PLAT_USER_DIR_HOME, &dir, NULL) == CORE_STATUS_OK) {
            location.set(core_strbuf_cstr(&dir));
        }
        core_strbuf_fini(&dir);
    }
    {
        IDENewProjectDialog dialog(location.cStr());
        if (dialog.exec(_dock) != UI_COMMAND_OK) {
            return false;
        }
        dialog.spec(spec);
    }
    return true;
}

void IDEProjectManager::runNew()
{
    IDENewProjectSpec spec;
    UIString          starter;
    CoreError         err;
    if (!askNewProject(&spec)) {
        return;
    }
    _lastLocation = spec.location;
    core_error_clear(&err);
    if (!closeDocuments()) {
        return;
    }
    if (!_workspace->create(spec, &starter, &err)) {
        tell("New project", err.message);
        return;
    }
    _dock->revealPanel(_panel);
    if (!starter.empty()) {
        _panel->reveal(starter.cStr());
        _documents->open(starter.cStr());
    }
}

bool IDEProjectManager::editSettings(IDEProjectSettingsDialog &dialog)
{
    return dialog.exec(_dock) == UI_COMMAND_OK;
}

/* The current document's file chosen in the Project panel, shown (IntelliJ's Select In). */
bool IDEProjectManager::canSelectIn() const
{
    return hasProject() && _documents->current() != NULL && _documents->current()->hasPath();
}

void IDEProjectManager::runSelectIn()
{
    _dock->showPanel(_panel);
    if (!_panel->reveal(_documents->current()->path().cStr())) {
        tell("Select in project view", "The file is not in the project's tree");
    }
}

void IDEProjectManager::openSettings(IDEProjectSettingsDialog::Tab tab)
{
    IDEProject *project = _workspace->project();
    CoreError   err;
    int                      active[IDE_LIST_COUNT];
    for (int l = 0; l < IDE_LIST_COUNT; l++) {
        active[l] = _workspace->active((IDEProjectList)l);
    }
    IDEProjectSettingsDialog dialog(*project, active, _workspace->platformGlobals(),
                                    _workspace->editorSettings());
    dialog.showTab(tab);
    if (!editSettings(dialog)) {
        return;
    }
    core_error_clear(&err);
    if (!_workspace->update(dialog.edited(), dialog.activeNames(), &err)) {
        tell("Project settings", err.message);
    }
}

void IDEProjectManager::runClose()
{
    if (closeDocuments()) {
        _workspace->close();
    }
}
