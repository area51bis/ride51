#include "ide/workspace/IDEProjectSettingsDialog.h"

#include "ide/build/IDEToolchains.h"
#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UIInputDialog.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UIMessageBox.h"
#include "ui/widgets/UITextButton.h"

#include <stdio.h>
#include <string.h>

enum { FIELD_CHARS = 40, NAME_CHARS = 32, DESCRIPTION_CHARS = 72, TEXT_MAX = 1024 };

static const char GENERAL_NOTE[] =
    "The project's own members, the same for every configuration. Lists: items separated "
    "by ';'.";
static const char PAGES_NOTE[] =
    "Each value is set here or inherited from where it says; Reset takes back the "
    "inherited one.";

/* ---- Names of configurations ---------------------------------------------------- */

/* Whether `name` may name a new configuration of the kind `run` says
 * (`except`: the index of the one being renamed); why not in `why`. */
static bool freeName(const IDEProject &project, bool run, const char *name, int except,
                     CoreError *why)
{
    int at;
    if (!IDEProject::validName(name, why)) {
        return false;
    }
    at = run ? project.findRun(name) : project.findConfig(name);
    if (at >= 0 && at != except) {
        core_error_set(why, CORE_STATUS_ALREADY_EXISTS, "The project has a %s configuration "
                       "named %s", run ? "run" : "build", name);
        return false;
    }
    return true;
}

/* New configuration: its name and what it copies. */
class IDENewConfigDialog : public UIDialog {
public:
    IDENewConfigDialog(const IDEProject &project, bool run)
        : UIDialog(run ? "New run configuration" : "New build configuration"),
          _project(project), _run(run), _name(new UITextInput(NAME_CHARS)),
          _from(new UIComboBox())
    {
        UIGrid *grid = new UIGrid();
        int     i, n = run ? _project.runCount() : _project.configCount();
        _name->setTextSize(NAME_CHARS, 1);
        grid->addRow(new UILabel("&Name:", _name), _name);
        grid->addRow(new UILabel("&Copy settings from:", _from), _from);
        add(grid);
        addButton(new UIButton("OK", UI_COMMAND_OK))->setDefault(true);
        addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
        setInitialFocus(_name);
        _from->addItem("Nothing");
        for (i = 0; i < n; i++) {
            _from->addItem(run ? _project.runName(i) : _project.configName(i));
        }
        _from->setSelected(0);
    }

    const UIString &name() const { return _name->text(); }
    int  from() const { return _from->selected() - 1; }

protected:
    virtual bool canEnd(UICommandId result)
    {
        CoreError why;
        core_error_clear(&why);
        if (result == UI_COMMAND_OK && !freeName(_project, _run, name().cStr(), -1, &why)) {
            UIMessageBox::show(this, "New configuration", why.message, UI_MESSAGE_OK);
            return false;
        }
        return true;
    }

private:
    const IDEProject &_project;
    bool              _run;
    UITextInput      *_name;
    UIComboBox       *_from;
};

/* Rename: a name no other configuration of its kind has. */
class IDERenameConfigDialog : public UIInputDialog {
public:
    IDERenameConfigDialog(const IDEProject &project, bool run, int index, const char *current)
        : UIInputDialog(run ? "Rename run configuration" : "Rename build configuration",
                        "&Name:", current, NAME_CHARS, NAME_CHARS),
          _project(project), _run(run), _index(index)
    {
    }

protected:
    virtual bool accept(const char *text)
    {
        CoreError why;
        core_error_clear(&why);
        if (!freeName(_project, _run, text, _index, &why)) {
            UIMessageBox::show(this, "Rename", why.message, UI_MESSAGE_OK);
            return false;
        }
        return true;
    }

private:
    const IDEProject &_project;
    bool              _run;
    int               _index;
};

/* ---- The dialog ---------------------------------------------------------------- */

/* The buttons' commands of the two selectors. */
#define CMD_NEW_CONFIG    "project.settings.newConfig"
#define CMD_RENAME_CONFIG "project.settings.renameConfig"
#define CMD_REMOVE_CONFIG "project.settings.removeConfig"
#define CMD_NEW_RUN       "project.settings.newRun"
#define CMD_RENAME_RUN    "project.settings.renameRun"
#define CMD_REMOVE_RUN    "project.settings.removeRun"

static const char RUN_NOTE[] =
    "How the program runs, in the run configuration chosen, over the active build "
    "configuration.";

IDEProjectSettingsDialog::IDEProjectSettingsDialog(const IDEProject &project, int config,
                                                   int run, const IDESettingsLayer *globals,
                                                   const IDEEditorLayers *editor)
    : UIDialog("Project settings"), _globals(globals), _editor(editor),
      _configs(new UIComboBox()),
      _runs(new UIComboBox()),
      _renameConfig(new UITextButton("Re&name...", CMD_RENAME_CONFIG)),
      _removeConfig(new UITextButton("Remo&ve", CMD_REMOVE_CONFIG)),
      _renameRun(new UITextButton("Re&name...", CMD_RENAME_RUN)),
      _removeRun(new UITextButton("Remo&ve", CMD_REMOVE_RUN)), _tabs(new UITabControl()),
      _codeStyle(new IDECodeStylePage(this)),
      _name(new UITextInput(TEXT_MAX)), _main(new UITextInput(TEXT_MAX)),
      _sources(new UITextInput(TEXT_MAX)), _resources(new UITextInput(TEXT_MAX)),
      _dist(new UITextInput(TEXT_MAX)), _description(new UIStaticText(""))
{
    int c;
    _project.assign(project);
    _activeConfig.set(_project.configName(config >= 0 ? config : 0));
    _activeRun.set(_project.runName(run >= 0 ? run : 0));
    for (c = 0; c < IDE_BUILD_CATEGORY_COUNT; c++) {
        _pages[c] = new IDESettingsPage((IDESettingCategory)c, _project.platform().cStr());
        _pages[c]->setListener(this);
    }
    _tabs->addTab("&General", makeGeneral());
    _tabs->addTab("&Build", makeBuild());
    _tabs->addTab("&Run", makeRun());
    _tabs->addTab("Code &Style", _codeStyle);
    _codeStyle->setLayers(&_project.codeStyle(), _editor);
    _description->setTextSize(DESCRIPTION_CHARS, 2);
    add(_tabs, 1);
    add(_description);
    addButton(new UIButton("OK", UI_COMMAND_OK))->setDefault(true);
    addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
    fillSelectors();
    _configs->setSelected(1 + activeConfigIndex());
    _runs->setSelected(CORE_MAX(_project.findRun(_activeRun.cStr()), 0));
    showLayers();
    _description->setText(GENERAL_NOTE);
}

IDEProjectSettingsDialog::~IDEProjectSettingsDialog() {}

/* What the project is, then its tools: the same for every configuration. */
UIWidget *IDEProjectSettingsDialog::makeGeneral()
{
    UIBox      *page = new UIBox(UI_VERTICAL, UI_SPACING_GROUP);
    UIGrid     *grid = new UIGrid();
    UITextInput *fields[] = { _name, _main, _sources, _resources, _dist };
    CoreStrBuf  list;
    size_t      i;

    for (i = 0; i < CORE_ARRAY_COUNT(fields); i++) {
        fields[i]->setTextSize(FIELD_CHARS, 1);
    }
    _name->setText(_project.name());
    _main->setText(_project.main().cStr());
    _dist->setText(_project.dist().cStr());
    core_strbuf_init(&list);
    IDESettingsPage::joinList(_project.sources(), &list);
    _sources->setText(core_strbuf_cstr(&list));
    core_strbuf_clear(&list);
    IDESettingsPage::joinList(_project.resources(), &list);
    _resources->setText(core_strbuf_cstr(&list));
    core_strbuf_fini(&list);
    grid->addRow(new UILabel("N&ame:", _name), _name);
    grid->addRow(new UILabel("Platform:"),
                 new UIStaticText(IDEToolchains::platformName(_project.platform().cStr())));
    grid->addRow(new UILabel("&Main file:", _main), _main);
    grid->addRow(new UILabel("Sour&ces:", _sources), _sources);
    grid->addRow(new UILabel("Reso&urces:", _resources), _resources);
    grid->addRow(new UILabel("&Dist:", _dist), _dist);
    grid->setColumnStretch(1, 1);
    page->add(grid);
    page->add(_pages[IDE_CATEGORY_TOOLS]);
    return page;
}

/* "<label> [selector] New... Rename... Remove". */
UIWidget *IDEProjectSettingsDialog::selectorRow(const char *label, UIComboBox *box, bool run)
{
    UIBox *row = new UIBox(UI_HORIZONTAL);
    row->add(new UILabel(label, box));
    row->add(box, 1);
    row->add(new UITextButton("N&ew...", run ? CMD_NEW_RUN : CMD_NEW_CONFIG));
    row->add(run ? _renameRun : _renameConfig);
    row->add(run ? _removeRun : _removeConfig);
    return row;
}

UIWidget *IDEProjectSettingsDialog::makeBuild()
{
    static const IDESettingCategory PAGES[] = { IDE_CATEGORY_BUILD, IDE_CATEGORY_PLATFORM,
                                                IDE_CATEGORY_FLAGS };
    static const char *const LABELS[] = { "B&uild", "&Platform", "Tool &options" };
    UIBox        *page = new UIBox(UI_VERTICAL);
    UITabControl *inner = new UITabControl();
    size_t        i;
    for (i = 0; i < CORE_ARRAY_COUNT(PAGES); i++) {
        inner->addTab(LABELS[i], _pages[PAGES[i]]);
    }
    page->add(selectorRow("C&onfiguration:", _configs, false));
    page->add(inner, 1);
    return page;
}

UIWidget *IDEProjectSettingsDialog::makeRun()
{
    UIBox *page = new UIBox(UI_VERTICAL);
    page->add(selectorRow("Run &configuration:", _runs, true));
    page->add(_pages[IDE_CATEGORY_RUN], 1);
    return page;
}

int IDEProjectSettingsDialog::activeConfigIndex() const
{
    int i = _project.findConfig(_activeConfig.cStr());
    return i >= 0 ? i : 0;
}

void IDEProjectSettingsDialog::fillSelectors()
{
    CoreStrBuf text;
    int        i, config = _configs->selected(), run = _runs->selected();

    _configs->clearItems();
    _configs->addItem("All configurations");
    _runs->clearItems();
    core_strbuf_init(&text);
    for (i = 0; i < _project.configCount(); i++) {
        core_strbuf_clear(&text);
        core_strbuf_append_fmt(&text, "%s%s", _project.configName(i),
                               _activeConfig.equals(_project.configName(i)) ? " (active)" : "");
        _configs->addItem(core_strbuf_cstr(&text));
    }
    for (i = 0; i < _project.runCount(); i++) {
        core_strbuf_clear(&text);
        core_strbuf_append_fmt(&text, "%s%s", _project.runName(i),
                               _activeRun.equals(_project.runName(i)) ? " (active)" : "");
        _runs->addItem(core_strbuf_cstr(&text));
    }
    core_strbuf_fini(&text);
    _configs->setSelected(CORE_CLAMP(config, 0, _project.configCount()));
    _runs->setSelected(CORE_CLAMP(run, 0, _project.runCount() - 1));
}

/* Each page edits its tab's layer over the ones below it: General the project's own, Build
 * the configuration chosen (or the project's), Run the run configuration chosen. */
void IDEProjectSettingsDialog::showLayers()
{
    const IDESettingsLayer *layers[IDE_ORIGIN_COUNT] = { NULL, NULL, NULL, NULL, NULL };
    int                     config = chosenConfig(), c;

    _originNames[IDE_ORIGIN_DEFAULT].set("default");
    _originNames[IDE_ORIGIN_PLATFORM].set("platform");
    _originNames[IDE_ORIGIN_PROJECT].set("project");
    _originNames[IDE_ORIGIN_CONFIG].set(_project.configName(activeConfigIndex()));
    _originNames[IDE_ORIGIN_RUN].set("run");
    for (c = 0; c < IDE_ORIGIN_COUNT; c++) {
        _origins[c] = _originNames[c].cStr();
    }
    layers[IDE_ORIGIN_PLATFORM] = _globals;
    _inherited[TAB_GENERAL].resolve(_project.platform().cStr(), layers);
    layers[IDE_ORIGIN_PROJECT] = config >= 0 ? &_project.settings() : NULL;
    _inherited[TAB_BUILD].resolve(_project.platform().cStr(), layers);
    layers[IDE_ORIGIN_PROJECT] = &_project.settings();
    layers[IDE_ORIGIN_CONFIG] = &_project.config(activeConfigIndex());
    _inherited[TAB_RUN].resolve(_project.platform().cStr(), layers);
    for (c = 0; c < IDE_BUILD_CATEGORY_COUNT; c++) {
        Tab tab = c == IDE_CATEGORY_TOOLS ? TAB_GENERAL
                  : c == IDE_CATEGORY_RUN ? TAB_RUN
                                          : TAB_BUILD;
        IDESettingsLayer *layer = tab == TAB_GENERAL ? &_project.settings()
                                  : tab == TAB_RUN   ? &_project.run(chosenRun())
                                  : config >= 0      ? &_project.config(config)
                                                     : &_project.settings();
        _pages[c]->setLayer(layer, true, &_inherited[tab], _origins);
    }
    _renameConfig->setEnabled(config >= 0);
    _removeConfig->setEnabled(config >= 0 && _project.configCount() > 1);
    _removeRun->setEnabled(_project.runCount() > 1);
}

void IDEProjectSettingsDialog::selectConfig(int index)
{
    _configs->setSelected(index + 1);
    showLayers();
}

void IDEProjectSettingsDialog::selectRun(int index)
{
    _runs->setSelected(index);
    showLayers();
}

/* ---- Configurations ------------------------------------------------------------ */

bool IDEProjectSettingsDialog::askNew(bool run, UIString *name, int *copyFrom)
{
    IDENewConfigDialog ask(_project, run);
    if (ask.exec(this) != UI_COMMAND_OK) {
        return false;
    }
    *name = ask.name();
    *copyFrom = ask.from();
    return true;
}

bool IDEProjectSettingsDialog::askRename(const char *current, bool run, UIString *name)
{
    int index = run ? _project.findRun(current) : _project.findConfig(current);
    IDERenameConfigDialog ask(_project, run, index, current);
    if (ask.exec(this) != UI_COMMAND_OK) {
        return false;
    }
    *name = ask.text();
    return true;
}

bool IDEProjectSettingsDialog::confirm(const char *title, const char *text)
{
    return UIMessageBox::show(this, title, text, UI_MESSAGE_YES_NO) == UI_COMMAND_YES;
}

void IDEProjectSettingsDialog::tell(const char *title, const char *text)
{
    UIMessageBox::show(this, title, text, UI_MESSAGE_OK);
}

void IDEProjectSettingsDialog::addConfiguration(bool run)
{
    UIString name;
    int      from = -1, at;

    if (!askNew(run, &name, &from)) {
        return;
    }
    at = run ? _project.addRun(name.cStr(), from) : _project.addConfig(name.cStr(), from);
    if (at < 0) {
        CoreError why;
        core_error_clear(&why);
        freeName(_project, run, name.cStr(), -1, &why);
        tell("New configuration", why.message);
        return;
    }
    fillSelectors();
    if (run) {
        selectRun(at);
    } else {
        selectConfig(at);
    }
}

void IDEProjectSettingsDialog::renameConfiguration(bool run)
{
    int       index = run ? chosenRun() : chosenConfig();
    UIString  old, name;
    UIString &active = run ? _activeRun : _activeConfig;

    if (index < 0) {
        return;
    }
    old.set(run ? _project.runName(index) : _project.configName(index));
    if (!askRename(old.cStr(), run, &name) ||
        !(run ? _project.renameRun(index, name.cStr())
              : _project.renameConfig(index, name.cStr()))) {
        return;
    }
    if (active.equals(old.cStr())) {
        active = name;
    }
    fillSelectors();
    showLayers();
}

void IDEProjectSettingsDialog::removeConfiguration(bool run)
{
    int      index = run ? chosenRun() : chosenConfig();
    UIString old;
    char     text[TEXT_MAX];

    if (index < 0) {
        return;
    }
    old.set(run ? _project.runName(index) : _project.configName(index));
    snprintf(text, sizeof text, "Remove the %s configuration %s and its settings?",
             run ? "run" : "build", old.cStr());
    if (!confirm("Remove", text) ||
        !(run ? _project.removeRun(index) : _project.removeConfig(index))) {
        return;
    }
    if (run && _activeRun.equals(old.cStr())) {
        _activeRun.set(_project.runName(0));
    }
    if (!run && _activeConfig.equals(old.cStr())) {
        _activeConfig.set(_project.configName(0));
    }
    fillSelectors();
    if (run) {
        selectRun(0);
    } else {
        selectConfig(-1);
    }
}

/* ---- Notifications ----------------------------------------------------------- */

/* A field of General changed: the copy takes it now (dist when OK). */
void IDEProjectSettingsDialog::generalChanged(const UIWidget *field)
{
    UIStringList items;
    const char  *text = static_cast<const UITextInput *>(field)->text().cStr();
    if (field == _name) {
        _project.setName(text);
    } else if (field == _main) {
        _project.setMain(text);
    } else if (field == _sources || field == _resources) {
        IDESettingsPage::splitList(text, &items);
        (field == _sources ? _project.sources() : _project.resources()).assign(items);
    }
}

static const char CODE_STYLE_NOTE[] =
    "The project's code style, over the IDE's (Settings, Code Style): of every language, or "
    "of the one chosen.";

static const char *const NOTES[IDEProjectSettingsDialog::TAB_COUNT] = {   /* by Tab */
    GENERAL_NOTE, PAGES_NOTE, RUN_NOTE, CODE_STYLE_NOTE,
};

bool IDEProjectSettingsDialog::onNotify(const UINotification &n)
{
    static const struct {
        const char *command;
        void (IDEProjectSettingsDialog::*act)(bool run);
        bool        run;
    } ACTIONS[] = {
        { CMD_NEW_CONFIG, &IDEProjectSettingsDialog::addConfiguration, false },
        { CMD_RENAME_CONFIG, &IDEProjectSettingsDialog::renameConfiguration, false },
        { CMD_REMOVE_CONFIG, &IDEProjectSettingsDialog::removeConfiguration, false },
        { CMD_NEW_RUN, &IDEProjectSettingsDialog::addConfiguration, true },
        { CMD_RENAME_RUN, &IDEProjectSettingsDialog::renameConfiguration, true },
        { CMD_REMOVE_RUN, &IDEProjectSettingsDialog::removeConfiguration, true },
    };
    size_t i;
    if ((n.source == _configs || n.source == _runs) && n.kind == UI_NOTIFY_CHANGED) {
        showLayers();
        return true;
    }
    if (n.kind == UI_NOTIFY_CHANGED && (n.source == _name || n.source == _main ||
                                        n.source == _sources || n.source == _resources)) {
        generalChanged(n.source);
        return true;
    }
    if (n.source == _tabs && n.kind == UI_NOTIFY_CHANGED) {
        _description->setText(NOTES[CORE_CLAMP(_tabs->current(), 0, TAB_COUNT - 1)]);
    }
    for (i = 0; n.kind == UI_NOTIFY_COMMAND && i < CORE_ARRAY_COUNT(ACTIONS); i++) {
        if (n.command == UICommandId(ACTIONS[i].command)) {
            (this->*ACTIONS[i].act)(ACTIONS[i].run);
            return true;
        }
    }
    return UIDialog::onNotify(n);
}

void IDEProjectSettingsDialog::settingFocused(IDESettingsPage &page, const IDESettingInfo &info,
                                              const char *problem)
{
    UIString text;
    CORE_UNUSED(page);
    IDESettingsPage::describe(info, problem, &text);
    _description->setText(text.cStr());
}

void IDEProjectSettingsDialog::showTab(Tab tab)
{
    _tabs->setCurrent(tab);
    _description->setText(NOTES[tab]);
}

bool IDEProjectSettingsDialog::canEnd(UICommandId result)
{
    if (result == UI_COMMAND_OK && !_project.setDist(_dist->text().cStr())) {
        tell("Project settings", "Dist must be a directory inside the project's");
        _tabs->setCurrent(TAB_GENERAL);
        return false;
    }
    return true;
}
