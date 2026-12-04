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
    "The project's own members, the same for every configuration and target. Lists: items "
    "separated by ';'.";
static const char PAGES_NOTE[] =
    "Each value is set here or inherited from where it says; Reset takes back the "
    "inherited one.";

/* ---- Names of entries ---------------------------------------------------------- */

/* Whether `name` may name a new entry of `list` (`except`: the index of the one being
 * renamed); why not in `why`. */
static bool freeName(const IDEProject &project, IDEProjectList list, const char *name,
                     int except, CoreError *why)
{
    int at;
    if (!IDEProject::validName(name, why)) {
        return false;
    }
    at = project.find(list, name);
    if (at >= 0 && at != except) {
        core_error_set(why, CORE_STATUS_ALREADY_EXISTS, "The project has a %s named %s",
                       IDEProject::what(list), name);
        return false;
    }
    return true;
}

/* "zx48: ZX Spectrum": a target as the lists show it. */
static void targetText(const IDEProject &project, int target, CoreStrBuf *out)
{
    core_strbuf_append_fmt(out, "%s: %s", project.name(IDE_LIST_TARGET, target),
                           IDEToolchains::platformName(project.targetPlatform(target)));
}

/* New build configuration, target or run configuration: its name, a target's platform
 * (those with toolchains) and whose settings it copies. */
class IDENewEntryDialog : public UIDialog {
public:
    IDENewEntryDialog(const IDEProject &project, IDEProjectList list, const char *title)
        : UIDialog(title), _project(project), _list(list), _name(new UITextInput(NAME_CHARS)),
          _platform(list == IDE_LIST_TARGET ? new UIComboBox() : NULL),
          _from(new UIComboBox())
    {
        UIGrid    *grid = new UIGrid();
        CoreStrBuf text;
        int        i;
        _name->setTextSize(NAME_CHARS, 1);
        grid->addRow(new UILabel("&Name:", _name), _name);
        if (_platform) {
            for (i = 0; i < IDEToolchains::platformCount(); i++) {
                const char         *id = IDEToolchains::platformId(i);
                const IDEToolchain *any[1];
                if (IDEToolchains::platformToolchains(id, any, 1) > 0) {
                    _platformIds.add(id);
                    _platform->addItem(IDEToolchains::platformName(id));
                }
            }
            _platform->setSelected(0);
            grid->addRow(new UILabel("&Platform:", _platform), _platform);
        }
        grid->addRow(new UILabel("&Copy settings from:", _from), _from);
        add(grid);
        addButton(new UIButton("OK", UI_COMMAND_OK))->setDefault(true);
        addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
        setInitialFocus(_name);
        _from->addItem("Nothing");
        core_strbuf_init(&text);
        for (i = 0; i < _project.count(list); i++) {
            core_strbuf_clear(&text);
            if (list == IDE_LIST_TARGET) {
                targetText(_project, i, &text);
            } else {
                core_strbuf_append_cstr(&text, _project.name(list, i));
            }
            _from->addItem(core_strbuf_cstr(&text));
        }
        core_strbuf_fini(&text);
        _from->setSelected(0);
    }

    void entry(IDENewEntry *out) const
    {
        out->name = _name->text();
        out->from = _from->selected() - 1;
        out->platform.set(_platform ? _platformIds.at(_platform->selected()).cStr() : "");
    }

    virtual bool onNotify(const UINotification &n)
    {
        /* a target copied: its platform */
        if (n.source == _from && n.kind == UI_NOTIFY_CHANGED && _platform &&
            _from->selected() > 0) {
            int at = _platformIds.find(_project.targetPlatform(_from->selected() - 1));
            if (at >= 0) {
                _platform->setSelected(at);
            }
            return true;
        }
        return UIDialog::onNotify(n);
    }

protected:
    virtual bool canEnd(UICommandId result)
    {
        CoreError why;
        core_error_clear(&why);
        if (result == UI_COMMAND_OK &&
            !freeName(_project, _list, _name->text().cStr(), -1, &why)) {
            UIMessageBox::show(this, title().cStr(), why.message, UI_MESSAGE_OK);
            return false;
        }
        return true;
    }

private:
    const IDEProject &_project;
    IDEProjectList    _list;
    UITextInput      *_name;
    UIComboBox       *_platform;
    UIStringList      _platformIds;
    UIComboBox       *_from;
};

/* Rename: a name no other entry of its list has. */
class IDERenameEntryDialog : public UIInputDialog {
public:
    IDERenameEntryDialog(const IDEProject &project, IDEProjectList list, int index,
                         const char *title, const char *current)
        : UIInputDialog(title, "&Name:", current, NAME_CHARS, NAME_CHARS), _project(project),
          _list(list), _index(index)
    {
    }

protected:
    virtual bool accept(const char *text)
    {
        CoreError why;
        core_error_clear(&why);
        if (!freeName(_project, _list, text, _index, &why)) {
            UIMessageBox::show(this, "Rename", why.message, UI_MESSAGE_OK);
            return false;
        }
        return true;
    }

private:
    const IDEProject &_project;
    IDEProjectList    _list;
    int               _index;
};

/* ---- The dialog ---------------------------------------------------------------- */

/* Each list's selector: its label, "All ..." (NULL: none, a run configuration is always
 * one), its buttons' labels and commands, and the titles of its questions. */
static const struct {
    const char *label;
    const char *all;
    const char *buttons[3];    /* New..., Rename..., Remove */
    const char *commands[3];
    const char *newTitle;
    const char *renameTitle;
} SELECTORS[IDE_LIST_COUNT] = {
    { "C&onfiguration:", "All configurations", { "N&ew...", "Re&name...", "Remo&ve" },
      { "project.settings.newConfig", "project.settings.renameConfig",
        "project.settings.removeConfig" },
      "New build configuration", "Rename build configuration" },
    { "&Target:", "All targets", { "Ne&w...", "Ren&ame...", "R&emove" },
      { "project.settings.newTarget", "project.settings.renameTarget",
        "project.settings.removeTarget" },
      "New target", "Rename target" },
    { "Run &configuration:", NULL, { "N&ew...", "Re&name...", "Remo&ve" },
      { "project.settings.newRun", "project.settings.renameRun",
        "project.settings.removeRun" },
      "New run configuration", "Rename run configuration" },
};

/* The tab each category's page is on. */
static IDEProjectSettingsDialog::Tab tabOf(int category)
{
    return category == IDE_CATEGORY_TOOLS ? IDEProjectSettingsDialog::TAB_GENERAL
           : category == IDE_CATEGORY_RUN ? IDEProjectSettingsDialog::TAB_RUN
                                          : IDEProjectSettingsDialog::TAB_BUILD;
}

static const char RUN_NOTE[] =
    "How the program runs, in the run configuration chosen, over the active build "
    "configuration and target.";

IDEProjectSettingsDialog::IDEProjectSettingsDialog(const IDEProject &project,
                                                   const int active[IDE_LIST_COUNT],
                                                   IDEPlatformGlobals *globals,
                                                   const IDEEditorLayers *editor)
    : UIDialog("Project settings"), _globals(globals), _editor(editor),
      _tabs(new UITabControl()), _platforms(IDEToolchains::platformCount()),
      _pages(new IDESettingsPage *[IDEToolchains::platformCount() * IDE_BUILD_CATEGORY_COUNT]),
      _codeStyle(new IDECodeStylePage(this)), _name(new UITextInput(TEXT_MAX)),
      _main(new UITextInput(TEXT_MAX)), _sources(new UITextInput(TEXT_MAX)),
      _resources(new UITextInput(TEXT_MAX)), _dist(new UITextInput(TEXT_MAX)),
      _description(new UIStaticText(""))
{
    int l, p, c;
    _project.assign(project);
    for (l = 0; l < IDE_LIST_COUNT; l++) {
        _active[l].set(_project.name((IDEProjectList)l, active[l] >= 0 ? active[l] : 0));
        _selectors[l] = new UIComboBox();
        _rename[l] = new UITextButton(SELECTORS[l].buttons[1], SELECTORS[l].commands[1]);
        _remove[l] = new UITextButton(SELECTORS[l].buttons[2], SELECTORS[l].commands[2]);
    }
    for (p = 0; p < _platforms; p++) {
        for (c = 0; c < IDE_BUILD_CATEGORY_COUNT; c++) {
            pageOf(p, c) = new IDESettingsPage((IDESettingCategory)c,
                                               IDEToolchains::platformId(p));
            pageOf(p, c)->setListener(this);
        }
    }
    for (c = 0; c < IDE_BUILD_CATEGORY_COUNT; c++) {
        _shown[c] = -1;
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
    _selectors[IDE_LIST_CONFIG]->setSelected(1 + activeIndex(IDE_LIST_CONFIG));
    _selectors[IDE_LIST_TARGET]->setSelected(0);
    _selectors[IDE_LIST_RUN]->setSelected(activeIndex(IDE_LIST_RUN));
    showLayers();
    _description->setText(GENERAL_NOTE);
}

IDEProjectSettingsDialog::~IDEProjectSettingsDialog()
{
    delete[] _pages;   /* the pages are the holders' */
}

IDESettingsPage *&IDEProjectSettingsDialog::pageOf(int platform, int category) const
{
    return _pages[platform * IDE_BUILD_CATEGORY_COUNT + category];
}

IDESettingsPage *IDEProjectSettingsDialog::page(IDESettingCategory category) const
{
    return pageOf(_shown[category] >= 0 ? _shown[category] : 0, category);
}

/* The pages of `category`, one per platform, in one place: the platform's shown. */
UIWidget *IDEProjectSettingsDialog::categoryHolder(IDESettingCategory category)
{
    UIGrid *holder = new UIGrid(UI_SPACING_NONE);
    int     p;
    for (p = 0; p < _platforms; p++) {
        pageOf(p, category)->setVisible(false);
        holder->add(pageOf(p, category), p, 0);
    }
    holder->setColumnStretch(0, 1);
    return holder;
}

/* What the project is, then its tools: the same for every configuration and target. */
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
    grid->addRow(new UILabel("&Main file:", _main), _main);
    grid->addRow(new UILabel("Sour&ces:", _sources), _sources);
    grid->addRow(new UILabel("Reso&urces:", _resources), _resources);
    grid->addRow(new UILabel("&Dist:", _dist), _dist);
    grid->setColumnStretch(1, 1);
    page->add(grid);
    page->add(categoryHolder(IDE_CATEGORY_TOOLS));
    return page;
}

/* "<label> [selector] New... Rename... Remove", a row of `grid`. */
void IDEProjectSettingsDialog::addSelector(UIGrid *grid, IDEProjectList list)
{
    int row = grid->rowCount();
    grid->add(new UILabel(SELECTORS[list].label, _selectors[list]), row, 0);
    grid->add(_selectors[list], row, 1, 1, 1, UI_ALIGN_FILL);
    grid->add(new UITextButton(SELECTORS[list].buttons[0], SELECTORS[list].commands[0]), row,
              2);
    grid->add(_rename[list], row, 3);
    grid->add(_remove[list], row, 4);
    grid->setColumnStretch(1, 1);
}

UIWidget *IDEProjectSettingsDialog::makeBuild()
{
    static const IDESettingCategory PAGES[] = { IDE_CATEGORY_BUILD, IDE_CATEGORY_PLATFORM,
                                                IDE_CATEGORY_FLAGS };
    static const char *const LABELS[] = { "B&uild", "&Platform", "Tool &options" };
    UIBox        *page = new UIBox(UI_VERTICAL);
    UIGrid       *selectors = new UIGrid();
    UITabControl *inner = new UITabControl();
    size_t        i;
    for (i = 0; i < CORE_ARRAY_COUNT(PAGES); i++) {
        inner->addTab(LABELS[i], categoryHolder(PAGES[i]));
    }
    addSelector(selectors, IDE_LIST_CONFIG);
    addSelector(selectors, IDE_LIST_TARGET);
    page->add(selectors);
    page->add(inner, 1);
    return page;
}

UIWidget *IDEProjectSettingsDialog::makeRun()
{
    UIBox  *page = new UIBox(UI_VERTICAL);
    UIGrid *selector = new UIGrid();
    addSelector(selector, IDE_LIST_RUN);
    page->add(selector);
    page->add(categoryHolder(IDE_CATEGORY_RUN), 1);
    return page;
}

int IDEProjectSettingsDialog::activeIndex(IDEProjectList list) const
{
    return CORE_MAX(_project.find(list, _active[list].cStr()), 0);
}

int IDEProjectSettingsDialog::platformIndex(const char *platform) const
{
    int p;
    for (p = 0; p < _platforms; p++) {
        if (strcmp(IDEToolchains::platformId(p), platform) == 0) {
            return p;
        }
    }
    return 0;
}

int IDEProjectSettingsDialog::chosen(IDEProjectList list) const
{
    return _selectors[list]->selected() - (SELECTORS[list].all ? 1 : 0);
}

void IDEProjectSettingsDialog::fillSelectors()
{
    CoreStrBuf text;
    int        l, i;

    core_strbuf_init(&text);
    for (l = 0; l < IDE_LIST_COUNT; l++) {
        IDEProjectList list = (IDEProjectList)l;
        UIComboBox    *box = _selectors[l];
        int            was = box->selected(), first = SELECTORS[l].all ? 1 : 0;
        box->clearItems();
        if (SELECTORS[l].all) {
            box->addItem(SELECTORS[l].all);
        }
        for (i = 0; i < _project.count(list); i++) {
            core_strbuf_clear(&text);
            if (list == IDE_LIST_TARGET) {
                targetText(_project, i, &text);
            } else {
                core_strbuf_append_cstr(&text, _project.name(list, i));
            }
            if (_active[l].equals(_project.name(list, i))) {
                core_strbuf_append_cstr(&text, " (active)");
            }
            box->addItem(core_strbuf_cstr(&text));
        }
        box->setSelected(CORE_CLAMP(was, 0, first + _project.count(list) - 1));
    }
    core_strbuf_fini(&text);
}

/* The pages of `tab` become those of `platform`'s settings. */
void IDEProjectSettingsDialog::showPlatform(Tab tab, const char *platform)
{
    int p = platformIndex(platform), c;
    for (c = 0; c < IDE_BUILD_CATEGORY_COUNT; c++) {
        if (tabOf(c) != tab || _shown[c] == p) {
            continue;
        }
        if (_shown[c] >= 0) {
            pageOf(_shown[c], c)->setVisible(false);
        }
        pageOf(p, c)->setVisible(true);
        _shown[c] = p;
    }
}

/* Each page edits its tab's layer over the ones below it: General the project's own, Build
 * what the configuration and the target chosen say, Run the run configuration chosen over
 * the active configuration and target. */
void IDEProjectSettingsDialog::showLayers()
{
    const IDESettingsLayer *layers[IDE_ORIGIN_COUNT];
    IDESettingsLayer       *edited[TAB_CODE_STYLE];
    UIStringList            shared;
    int config = chosen(IDE_LIST_CONFIG), target = chosen(IDE_LIST_TARGET);
    int activeConfig = activeIndex(IDE_LIST_CONFIG), activeTarget = activeIndex(IDE_LIST_TARGET);
    int buildTarget = target >= 0 ? target : activeTarget;
    int t, o, c, l;

    _project.targetPlatforms(&shared);
    for (t = 0; t < TAB_CODE_STYLE; t++) {
        int         tabTarget = t == TAB_BUILD ? buildTarget : activeTarget;
        int         tabConfig = t == TAB_BUILD ? config : activeConfig;
        const char *platform = _project.targetPlatform(tabTarget);
        CoreStrBuf  pair;

        for (o = 0; o < IDE_ORIGIN_COUNT; o++) {
            layers[o] = NULL;
        }
        layers[IDE_ORIGIN_PLATFORM] = _globals ? &_globals->layer(platform) : NULL;
        core_strbuf_init(&pair);
        core_strbuf_append_fmt(&pair, "%s | %s", _project.name(IDE_LIST_TARGET, tabTarget),
                               _project.name(IDE_LIST_CONFIG, CORE_MAX(tabConfig, 0)));
        _originNames[t][IDE_ORIGIN_DEFAULT].set("default");
        _originNames[t][IDE_ORIGIN_PLATFORM].set("platform");
        _originNames[t][IDE_ORIGIN_PROJECT].set("project");
        _originNames[t][IDE_ORIGIN_CONFIG].set(
            _project.name(IDE_LIST_CONFIG, CORE_MAX(tabConfig, 0)));
        _originNames[t][IDE_ORIGIN_TARGET].set(_project.name(IDE_LIST_TARGET, tabTarget));
        _originNames[t][IDE_ORIGIN_TARGET_CONFIG].set(core_strbuf_cstr(&pair));
        _originNames[t][IDE_ORIGIN_RUN].set("run");
        core_strbuf_fini(&pair);
        for (o = 0; o < IDE_ORIGIN_COUNT; o++) {
            _origins[t][o] = _originNames[t][o].cStr();
        }
        if (t == TAB_GENERAL) {
            edited[t] = &_project.settings();
        } else if (t == TAB_RUN) {
            layers[IDE_ORIGIN_PROJECT] = &_project.settings();
            layers[IDE_ORIGIN_CONFIG] = &_project.layer(IDE_LIST_CONFIG, activeConfig);
            layers[IDE_ORIGIN_TARGET] = &_project.layer(IDE_LIST_TARGET, activeTarget);
            layers[IDE_ORIGIN_TARGET_CONFIG] =
                _project.findTargetConfig(activeTarget, activeConfig);
            edited[t] = &_project.layer(IDE_LIST_RUN, chosen(IDE_LIST_RUN));
        } else if (config < 0 && target < 0) {
            edited[t] = &_project.settings();
        } else {
            layers[IDE_ORIGIN_PROJECT] = &_project.settings();
            if (config >= 0 && target >= 0) {
                layers[IDE_ORIGIN_CONFIG] = &_project.layer(IDE_LIST_CONFIG, config);
                layers[IDE_ORIGIN_TARGET] = &_project.layer(IDE_LIST_TARGET, target);
                edited[t] = &_project.targetConfig(target, config);
            } else {
                edited[t] = config >= 0 ? &_project.layer(IDE_LIST_CONFIG, config)
                                        : &_project.layer(IDE_LIST_TARGET, target);
            }
        }
        _inherited[t].resolve(platform, layers, &shared);
        showPlatform((Tab)t, platform);
    }
    for (c = 0; c < IDE_BUILD_CATEGORY_COUNT; c++) {
        Tab tab = tabOf(c);
        IDESettingsPage *shown = page((IDESettingCategory)c);
        UIWidget        *holder = shown->parent();
        shown->setLayer(edited[tab], true, &_inherited[tab], _origins[tab]);
        /* laid out with what it shows now (a platform's page shown, its origins' widths):
         * each level, as one of the same size is not laid out by its parent */
        if (holder && holder->parent()) {
            holder->parent()->layout();
        }
        if (holder) {
            holder->layout();
        }
        shown->layout();
    }
    for (l = 0; l < IDE_LIST_COUNT; l++) {
        _rename[l]->setEnabled(chosen((IDEProjectList)l) >= 0);
        _remove[l]->setEnabled(chosen((IDEProjectList)l) >= 0 &&
                               _project.count((IDEProjectList)l) > 1);
    }
}

void IDEProjectSettingsDialog::select(IDEProjectList list, int index)
{
    _selectors[list]->setSelected(index + (SELECTORS[list].all ? 1 : 0));
    showLayers();
}

/* ---- Entries ----------------------------------------------------------------------- */

bool IDEProjectSettingsDialog::askNew(IDEProjectList list, IDENewEntry *entry)
{
    IDENewEntryDialog ask(_project, list, SELECTORS[list].newTitle);
    if (ask.exec(this) != UI_COMMAND_OK) {
        return false;
    }
    ask.entry(entry);
    return true;
}

bool IDEProjectSettingsDialog::askRename(IDEProjectList list, const char *current,
                                         UIString *name)
{
    IDERenameEntryDialog ask(_project, list, _project.find(list, current),
                             SELECTORS[list].renameTitle, current);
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

void IDEProjectSettingsDialog::addEntry(IDEProjectList list)
{
    IDENewEntry entry;
    int         at;

    if (!askNew(list, &entry)) {
        return;
    }
    at = _project.add(list, entry.name.cStr(), entry.from,
                      list == IDE_LIST_TARGET ? entry.platform.cStr() : NULL);
    if (at < 0) {
        CoreError why;
        core_error_clear(&why);
        freeName(_project, list, entry.name.cStr(), -1, &why);
        tell(SELECTORS[list].newTitle, why.message);
        return;
    }
    fillSelectors();
    select(list, at);
}

void IDEProjectSettingsDialog::renameEntry(IDEProjectList list)
{
    int      index = chosen(list);
    UIString old, name;

    if (index < 0) {
        return;
    }
    old.set(_project.name(list, index));
    if (!askRename(list, old.cStr(), &name) || !_project.rename(list, index, name.cStr())) {
        return;
    }
    if (_active[list].equals(old.cStr())) {
        _active[list] = name;
    }
    fillSelectors();
    showLayers();
}

void IDEProjectSettingsDialog::removeEntry(IDEProjectList list)
{
    int      index = chosen(list);
    UIString old;
    char     text[TEXT_MAX];

    if (index < 0) {
        return;
    }
    old.set(_project.name(list, index));
    snprintf(text, sizeof text, "Remove the %s %s and its settings?", IDEProject::what(list),
             old.cStr());
    if (!confirm("Remove", text) || !_project.remove(list, index)) {
        return;
    }
    if (_active[list].equals(old.cStr())) {
        _active[list].set(_project.name(list, 0));
    }
    fillSelectors();
    select(list, SELECTORS[list].all ? -1 : 0);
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
    static void (IDEProjectSettingsDialog::*const ACTIONS[3])(IDEProjectList list) = {
        &IDEProjectSettingsDialog::addEntry, &IDEProjectSettingsDialog::renameEntry,
        &IDEProjectSettingsDialog::removeEntry,
    };
    int l, a;
    for (l = 0; l < IDE_LIST_COUNT; l++) {
        if (n.source == _selectors[l] && n.kind == UI_NOTIFY_CHANGED) {
            showLayers();
            return true;
        }
        for (a = 0; n.kind == UI_NOTIFY_COMMAND && a < 3; a++) {
            if (n.command == UICommandId(SELECTORS[l].commands[a])) {
                (this->*ACTIONS[a])((IDEProjectList)l);
                return true;
            }
        }
    }
    if (n.kind == UI_NOTIFY_CHANGED && (n.source == _name || n.source == _main ||
                                        n.source == _sources || n.source == _resources)) {
        generalChanged(n.source);
        return true;
    }
    if (n.source == _tabs && n.kind == UI_NOTIFY_CHANGED) {
        _description->setText(NOTES[CORE_CLAMP(_tabs->current(), 0, TAB_COUNT - 1)]);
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

/* Nothing described once the focus leaves the settings: the note again. */
void IDEProjectSettingsDialog::settingLeft(IDESettingsPage &page)
{
    CORE_UNUSED(page);
    _description->setText(NOTES[CORE_CLAMP(_tabs->current(), 0, TAB_COUNT - 1)]);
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
