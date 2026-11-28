#include "ide/workspace/IDEProjectManager.h"

#include "core/path.h"
#include "plat/fs.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIMessageBox.h"

#include <string.h>

static const char CONFIG_PREFIX[] = "project.buildConfig.";
static const char RUN_PREFIX[] = "project.runConfig.";
static const char NO_PROJECT[] = "project.none";   /* the submenus' entry without a project */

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
    { "project.open", "&Open project...", PLAT_KEY_NONE, 0, &IDEProjectManager::runOpen,
      &IDEProjectManager::always },
    { "project.close", "&Close project", PLAT_KEY_NONE, 0, &IDEProjectManager::runClose,
      &IDEProjectManager::hasProject },
    { "project.settings", "Project &settings...", PLAT_KEY_NONE, 0,
      &IDEProjectManager::runSettings, &IDEProjectManager::hasProject },
    /* IntelliJ's Select In ▸ Project View */
    { "project.selectIn", "Select in pro&ject view", PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_F1),
      PLAT_MOD_ALT, &IDEProjectManager::runSelectIn, &IDEProjectManager::canSelectIn },
};

IDEProjectManager::IDEProjectManager(IDEWorkspace *workspace, IDEDocuments *documents,
                                     UIDockArea *dock, UICommandTable &commands)
    : _workspace(workspace), _documents(documents), _dock(dock), _commands(commands),
      _panel(new IDEProjectPanel(workspace, documents, commands)), _configMenu(NULL),
      _runMenu(NULL)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        commands.add(COMMANDS[i].id, COMMANDS[i].label,
                     UIShortcut(COMMANDS[i].key, COMMANDS[i].modifiers), this);
    }
    commands.add(NO_PROJECT, "No project open", UIShortcut(), this);
    commands.setIcon("project.settings", UI_ICON_SETTINGS);
    _dock->addPanel(_panel);
    _workspace->addListener(this);
}

IDEProjectManager::~IDEProjectManager()
{
    _panel->detach();   /* the dock destroys it, after the workspace is gone */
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

int IDEProjectManager::configOf(UICommandId id, bool *run) const
{
    const IDEProject *project = _workspace->project();
    const char       *text = id.text();
    *run = strncmp(text, RUN_PREFIX, sizeof RUN_PREFIX - 1) == 0;
    if (!project) {
        return -1;
    }
    if (*run) {
        return project->findRun(text + sizeof RUN_PREFIX - 1);
    }
    if (strncmp(text, CONFIG_PREFIX, sizeof CONFIG_PREFIX - 1) == 0) {
        return project->findConfig(text + sizeof CONFIG_PREFIX - 1);
    }
    return -1;
}

bool IDEProjectManager::commandEnabled(UICommandId id)
{
    const Command *c = find(id);
    bool           run;
    return c ? (this->*c->enabled)() : configOf(id, &run) >= 0;
}

bool IDEProjectManager::commandChecked(UICommandId id)
{
    bool run;
    int  index = configOf(id, &run);
    return index >= 0 && index == (run ? _workspace->activeRun() : _workspace->activeConfig());
}

void IDEProjectManager::commandExecute(UICommandId id)
{
    const Command *c = find(id);
    bool           run;
    int            index;
    if (c) {
        if ((this->*c->enabled)()) {
            (this->*c->run)();
        }
        return;
    }
    index = configOf(id, &run);
    if (index >= 0 && run) {
        _workspace->setActiveRun(index);
    } else if (index >= 0) {
        _workspace->setActiveConfig(index);
    }
}

/* ---- The menu ---------------------------------------------------------------- */

UIMenu *IDEProjectManager::createMenu(const char *label)
{
    UIMenu *menu = new UIMenu(label);
    _configMenu = new UIMenu("&Build configuration");
    _runMenu = new UIMenu("&Run configuration");
    menu->addCommand("project.new");
    menu->addCommand("project.open");
    menu->addCommand("project.close");
    menu->addSeparator();
    menu->addSubmenu(_configMenu);
    menu->addSubmenu(_runMenu);
    menu->addSeparator();
    menu->addCommand("project.settings");
    fillMenus();
    return menu;
}

/* The submenus hold the project's configurations; their commands are made
 * the first time a name is seen and stay (a later project may have it). */
void IDEProjectManager::fillMenus()
{
    const IDEProject *project = _workspace->project();
    UIMenu           *menus[2];
    CoreStrBuf        id;
    int               m, i;

    if (!_configMenu) {
        return;
    }
    menus[0] = _configMenu;
    menus[1] = _runMenu;
    core_strbuf_init(&id);
    for (m = 0; m < 2; m++) {
        int n = !project ? 0 : m == 0 ? project->configCount() : project->runCount();
        menus[m]->clear();
        if (n == 0) {
            menus[m]->addCommand(NO_PROJECT);
        }
        for (i = 0; i < n; i++) {
            const char *name = m == 0 ? project->configName(i) : project->runName(i);
            UICommandId command;
            core_strbuf_clear(&id);
            core_strbuf_append_fmt(&id, "%s%s", m == 0 ? CONFIG_PREFIX : RUN_PREFIX, name);
            command = core_strbuf_cstr(&id);
            if (!_commands.exists(command)) {
                command = _commands.add(command, name, UIShortcut(), this);
            } else {
                command = _commands.setHandler(command, this);
            }
            menus[m]->addCommand(command);
        }
    }
    core_strbuf_fini(&id);
}

void IDEProjectManager::workspaceChanged(IDEWorkspace &workspace, unsigned what)
{
    CORE_UNUSED(workspace);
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

bool IDEProjectManager::openProject(const char *file)
{
    CoreError err;
    core_error_clear(&err);
    if (!closeDocuments()) {
        return false;
    }
    if (!_workspace->open(file, &err)) {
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
    IDEProjectSettingsDialog dialog(*project, _workspace->activeConfig(),
                                    _workspace->activeRun(),
                                    _workspace->globals(project->platform().cStr()),
                                    _workspace->editorSettings());
    dialog.showTab(tab);
    if (!editSettings(dialog)) {
        return;
    }
    core_error_clear(&err);
    if (!_workspace->update(dialog.edited(), dialog.activeConfig().cStr(),
                            dialog.activeRun().cStr(), &err)) {
        tell("Project settings", err.message);
    }
}

void IDEProjectManager::runClose()
{
    if (closeDocuments()) {
        _workspace->close();
    }
}
