#include "ide/tools/IDEPlatformsDialog.h"

#include "core/path.h"
#include "ide/build/IDELibraries.h"
#include "ide/build/IDEToolchains.h"
#include "ide/tools/IDECatalog.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UIMessageBox.h"

#include <stdio.h>
#include <string.h>

/* The buttons' own commands, handled here. */
#define CMD_INSTALL   "tools.platforms.install"
#define CMD_UNINSTALL "tools.platforms.uninstall"
#define CMD_MINE      "tools.platforms.mine"
#define CMD_FORGET    "tools.platforms.forget"
#define CMD_CATALOG   "tools.platforms.catalog"

enum {
    PLATFORM_CHARS = 14,
    TOOL_CHARS = 48,
    LIST_LINES = 3,   /* each of the right's lists; the platforms' as both */
    DETAIL_CHARS = 60,
    PROGRESS_CHARS = 36,
    MESSAGE_MAX = 1024
};

static const char *const PHASE_NAMES[] = { "Downloading", "Checking", "Unpacking",
                                           "Putting in place" };

/* Read-only text of a fixed size: the details change with the tool chosen
 * and the dialog keeps its size. */
class IDEFixedText : public UIStaticText {
public:
    IDEFixedText(int columns, int lines) : UIStaticText(""), _columns(columns), _lines(lines) {}
    virtual UISize preferredSize() const
    {
        const UILook *l = look();
        return l ? UISize(_columns * l->charWidth(), _lines * l->lineHeight()) : size();
    }

private:
    int _columns;
    int _lines;
};

/* What a tool is on this machine, in words. */
struct ToolState {
    UIString state;       /* the details' line */
    UIString brief;       /* the list's */
    UIString where;
    UIString installed;   /* the version the IDE installed, empty if none */
    bool     configured;
};

static void describe(const IDETools &tools, const IDEToolInfo &tool, ToolState *out)
{
    IDEToolLocation at;
    bool found = tools.locate(tool, &at, NULL);
    char text[MESSAGE_MAX];

    out->configured = tools.configuredPath(tool.id)[0] != 0;
    out->installed.set("");
    tools.installedVersion(tool, &out->installed);
    out->where.set(found ? at.root.cStr() : "");
    if (tool.bundled) {
        out->state.set(found ? "Comes with RIDE51" : "Comes with RIDE51: not beside its program");
        out->brief.set(found ? "with RIDE51" : "missing");
    } else if (out->configured) {
        out->where.set(tools.configuredPath(tool.id));
        out->state.set(found ? "Your own installation" : "Your own installation: not found there");
        out->brief.set(found ? "your own" : "your own, not found");
    } else if (out->installed.length() > 0) {
        bool update = strcmp(out->installed.cStr(), tool.version) != 0;
        snprintf(text, sizeof text, "Installed by RIDE51, version %s%s%s",
                 out->installed.cStr(), update ? "; offered: " : "", update ? tool.version : "");
        out->state.set(text);
        out->brief.set(update ? "installed, update offered" : "installed");
    } else if (found && at.source == IDE_TOOL_INSTALLED) {
        out->state.set("In RIDE51's tools, not installed by it");
        out->brief.set("in RIDE51's tools");
    } else if (found) {
        out->state.set("Installed on the system");
        out->brief.set("on the system");
    } else {
        out->state.set("Not installed");
        out->brief.set("not installed");
    }
}

/* "github.com" of "https://github.com/...". */
static void urlHost(const char *url, char *out, size_t size)
{
    const char *start = strstr(url, "://");
    const char *end;
    start = start ? start + 3 : url;
    end = strchr(start, '/');
    snprintf(out, size, "%.*s", (int)(end ? end - start : (ptrdiff_t)strlen(start)), start);
}

static double megabytes(uint64_t bytes)
{
    return (double)bytes / (1024.0 * 1024.0);
}

/* ---- The dialog ---------------------------------------------------------------- */

IDEPlatformsDialog::IDEPlatformsDialog(IDETools *tools, AppLoop *loop)
    : UIDialog("Platforms and tools"), _tools(tools), _loop(loop),
      _install(loop, tools->installDir()), _timer(this), _platforms(new UIListBox()),
      _toolList(new UIListBox()), _libraryList(new UIListBox()),
      _about(new IDEFixedText(DETAIL_CHARS, 2)), _version(new IDEFixedText(DETAIL_CHARS, 1)),
      _license(new IDEFixedText(DETAIL_CHARS, 1)), _works(new IDEFixedText(DETAIL_CHARS, 1)),
      _state(new IDEFixedText(DETAIL_CHARS, 1)), _where(new IDEFixedText(DETAIL_CHARS, 1)),
      _catalog(new IDEFixedText(DETAIL_CHARS, 1)),
      _installButton(new UIButton("&Install", CMD_INSTALL)),
      _uninstall(new UIButton("&Uninstall", CMD_UNINSTALL)),
      _mine(new UIButton("&Locate...", CMD_MINE)),
      _forget(new UIButton("&Forget my path", CMD_FORGET)),
      _catalogProblems(new UIButton("Ca&talog problems...", CMD_CATALOG)),
      _progress(new UIProgressBar()),
      _progressText(new IDEFixedText(PROGRESS_CHARS, 1)), _shownCount(0), _libraryCount(0),
      _libraryChosen(false)
{
    UIBox *lists = new UIBox(UI_HORIZONTAL, UI_SPACING_GROUP);
    UIBox *left = new UIBox(UI_VERTICAL), *right = new UIBox(UI_VERTICAL);
    UIBox *work = new UIBox(UI_VERTICAL), *actions = new UIBox(UI_HORIZONTAL);
    UIBox *progress = new UIBox(UI_HORIZONTAL);
    UIGrid *details = new UIGrid();
    int i;

    _platforms->setFramed(true);
    _platforms->setTextSize(PLATFORM_CHARS, LIST_LINES);
    left->add(new UILabel("&Platforms", _platforms));
    left->add(_platforms, 1);
    _toolList->setFramed(true);
    _toolList->setTextSize(TOOL_CHARS, LIST_LINES);
    right->add(new UILabel("&Compilers and tools", _toolList));
    right->add(_toolList, 1);
    _libraryList->setFramed(true);
    _libraryList->setTextSize(TOOL_CHARS, LIST_LINES);
    right->add(new UILabel("Li&braries", _libraryList));
    right->add(_libraryList, 1);
    lists->add(left);
    lists->add(right, 1);
    details->add(_about, 0, 0, 1, 2);
    details->addRow(new UILabel("Version:"), _version);
    details->addRow(new UILabel("Licence:"), _license);
    details->addRow(new UILabel("Works with:"), _works);
    details->addRow(new UILabel("State:"), _state);
    details->addRow(new UILabel("Where:"), _where);
    details->addRow(new UILabel("Catalog:"), _catalog);
    details->setColumnStretch(1, 1);
    actions->add(_installButton);
    actions->add(_uninstall);
    actions->add(_mine);
    actions->add(_forget);
    actions->addStretch();
    _progress->setMaximum(1000);
    progress->add(_progress, 1);
    progress->add(_progressText);
    work->add(actions);
    work->add(progress);
    add(lists, 1);
    add(details);
    add(work);
    addLeftButton(_catalogProblems);
    addButton(new UIButton("Close", UI_COMMAND_CANCEL));
    for (i = 0; i < IDEToolchains::platformCount(); i++) {
        _platforms->addItem(IDEToolchains::platformName(IDEToolchains::platformId(i)));
    }
    _platforms->setSelected(0);
    setInitialFocus(_toolList);
    fillTools();
    showCatalog();
}

IDEPlatformsDialog::~IDEPlatformsDialog() {}

const IDEToolInfo *IDEPlatformsDialog::selectedTool() const
{
    int at = (_libraryChosen ? _libraryList : _toolList)->selected();
    if (_libraryChosen) {
        return at >= 0 && at < _libraryCount ? _libraries[at] : NULL;
    }
    return at >= 0 && at < _shownCount ? _shown[at] : NULL;
}

void IDEPlatformsDialog::select(const IDEToolInfo &tool)
{
    const IDEToolInfo *tools[MAX_TOOLS];
    int p, i;
    for (p = 0; p < IDEToolchains::platformCount(); p++) {
        int n = IDEToolchains::platformTools(IDEToolchains::platformId(p), tools, MAX_TOOLS);
        for (i = 0; i < n; i++) {
            if (tools[i] == &tool) {
                _platforms->setSelected(p);
                _libraryChosen = tool.library;
                fillTools();   /* keeps the one chosen: none yet of this platform's */
                const IDEToolInfo *const *shown = tool.library ? _libraries : _shown;
                int count = tool.library ? _libraryCount : _shownCount;
                for (int k = 0; k < count; k++) {
                    if (shown[k] == &tool) {
                        (tool.library ? _libraryList : _toolList)->setSelected(k);
                    }
                }
                showTool();
                return;
            }
        }
    }
}

/* The chosen platform's tools, its compilers and tools apart from its libraries; the chosen
 * one kept when it is there (else the first compiler). */
void IDEPlatformsDialog::fillTools()
{
    const IDEToolInfo *chosen = selectedTool();
    const IDEToolInfo *all[MAX_TOOLS];
    int platform = _platforms->selected(), count, i, selected = -1, selectedLibrary = -1;
    char row[MESSAGE_MAX];

    count = platform >= 0 ? IDEToolchains::platformTools(IDEToolchains::platformId(platform),
                                                         all, MAX_TOOLS)
                          : 0;
    _shownCount = 0;
    _libraryCount = 0;
    _toolList->clear();
    _libraryList->clear();
    for (i = 0; i < count; i++) {
        ToolState s;
        describe(*_tools, *all[i], &s);
        snprintf(row, sizeof row, "%s - %s", all[i]->name, s.brief.cStr());
        if (all[i]->library) {
            selectedLibrary = all[i] == chosen ? _libraryCount : selectedLibrary;
            _libraries[_libraryCount++] = all[i];
            _libraryList->addItem(row);
        } else {
            selected = all[i] == chosen ? _shownCount : selected;
            _shown[_shownCount++] = all[i];
            _toolList->addItem(row);
        }
    }
    _libraryChosen = selectedLibrary >= 0;
    if (!_libraryChosen && selected < 0 && _shownCount > 0) {
        selected = 0;
    }
    _toolList->setSelected(selected);
    _libraryList->setSelected(selectedLibrary);
    showTool();
}

/* What `tool` works with: a library's toolchains and the libraries it needs; a compiler's
 * libraries (those with a build for its profile). */
void IDEPlatformsDialog::showWorks(const IDEToolInfo &tool)
{
    const IDELibrary *library = tool.library ? IDELibraries::find(tool.id) : NULL;
    CoreStrBuf        text;
    core_strbuf_init(&text);
    if (library != NULL) {
        for (int i = 0; i < IDEToolchains::count(); i++) {
            const IDEToolchain &t = IDEToolchains::at(i);
            if (IDELibraries::buildFor(*library, t.id) != NULL &&
                IDEToolchains::inList(tool.platforms, t.platform) &&
                strstr(core_strbuf_cstr(&text), t.name) == NULL) {
                core_strbuf_append_fmt(&text, "%s%s", text.len > 0 ? ", " : "", t.name);
            }
        }
        for (const char *const *need = library->needs; need && *need; need++) {
            const IDELibrary *needed = IDELibraries::find(*need);
            core_strbuf_append_fmt(&text, "%s%s", need == library->needs ? "; needs " : ", ",
                                   needed ? needed->name : *need);
        }
    } else if (!tool.library) {
        const IDEToolchain *toolchain = IDEToolchains::ofTool(tool);
        for (int i = 0; toolchain != NULL && i < IDELibraries::count(); i++) {
            if (IDELibraries::buildFor(IDELibraries::at(i), toolchain->id) != NULL) {
                core_strbuf_append_fmt(&text, "%s%s", text.len > 0 ? ", " : "",
                                       IDELibraries::at(i).name);
            }
        }
    }
    _works->setText(text.len > 0 ? core_strbuf_cstr(&text) : "-");
    core_strbuf_fini(&text);
}

void IDEPlatformsDialog::showTool()
{
    const IDEToolInfo *tool = selectedTool();
    const IDEToolHost *host = tool ? IDETools::host(*tool) : NULL;
    bool running = _install.running();
    char text[MESSAGE_MAX], from[256];
    ToolState s;

    if (!tool) {
        int platform = _platforms->selected();
        snprintf(text, sizeof text, "No tools for %s yet",
                 platform >= 0 ? IDEToolchains::platformName(IDEToolchains::platformId(platform))
                               : "this platform");
        _about->setText(text);
        _version->setText("");
        _license->setText("");
        _works->setText("");
        _state->setText("");
        _where->setText("");
        _installButton->setEnabled(false);
        _uninstall->setEnabled(false);
        _mine->setEnabled(false);
        _forget->setEnabled(false);
        showProgress();
        return;
    }
    describe(*_tools, *tool, &s);
    _about->setText(tool->description);
    if (tool->bundled) {
        snprintf(text, sizeof text, "%s", tool->version);
    } else if (host && host->download) {
        urlHost(host->download->url, from, sizeof from);
        snprintf(text, sizeof text, "%s, %.1f MB from %s", tool->version,
                 megabytes(host->download->size), from);
    } else {
        snprintf(text, sizeof text, "%s, not offered for this computer (%s)", tool->version,
                 CORE_HOST_ID);
    }
    _version->setText(text);
    _license->setText(tool->license);
    showWorks(*tool);
    _state->setText(s.state.cStr());
    _where->setText(s.where.length() > 0 ? s.where.cStr() : "-");
    if (running) {
        _installButton->setLabel("&Cancel");
        _installButton->setEnabled(_install.tool() == tool);
    } else {
        _installButton->setLabel(s.installed.length() > 0 ? "&Update" : "&Install");
        _installButton->setEnabled(host && host->download && !s.configured &&
                                   strcmp(s.installed.cStr(), tool->version) != 0);
    }
    _uninstall->setEnabled(!running && s.installed.length() > 0);
    _mine->setEnabled(!running && !tool->bundled);
    _forget->setEnabled(!running && s.configured && !tool->bundled);
    showProgress();
}

void IDEPlatformsDialog::showProgress()
{
    char text[MESSAGE_MAX];
    _progress->setShowText(_install.running());
    if (!_install.running()) {
        _progress->setValue(0);
        _progressText->setText("");
        return;
    }
    uint64_t done = _install.done(), total = _install.total();
    const char *phase = PHASE_NAMES[_install.phase()];
    if (total > 0) {
        _progress->setValue((int)(done * 1000u / total));
        snprintf(text, sizeof text, "%s: %.1f of %.1f MB", phase, megabytes(done),
                 megabytes(total));
    } else {
        snprintf(text, sizeof text, "%s", phase);
    }
    _progressText->setText(text);
}

/* ---- Actions --------------------------------------------------------------------- */

void IDEPlatformsDialog::startInstall()
{
    const IDEToolInfo *tool = selectedTool();
    if (_install.running()) {
        _install.cancel();   /* the button is Cancel meanwhile */
        return;
    }
    if (tool) {
        install(*tool, NULL);
    }
}

void IDEPlatformsDialog::install(const IDEToolInfo &tool, const char *why)
{
    const IDEToolHost *host = IDETools::host(tool);
    char text[MESSAGE_MAX], title[256], from[256];
    if (!host || !host->download) {
        return;
    }
    urlHost(host->download->url, from, sizeof from);
    snprintf(title, sizeof title, "Install %s", tool.name);
    snprintf(text, sizeof text,
             "%s%s%s %s is downloaded from %s (%.1f MB) and installed in %s.\n\n"
             "Its licence: %s, %s\n\nInstall it under that licence?",
             why ? why : "", why ? "\n\n" : "", tool.name, tool.version, from,
             megabytes(host->download->size), _tools->installDir(), tool.license,
             tool.licenseUrl);
    if (ask(title, text, UI_MESSAGE_YES_NO) != UI_COMMAND_YES) {
        return;
    }
    if (_install.start(tool, *host->download, this)) {
        _timer.start(_loop, PROGRESS_MS, true);
    }
    showTool();
}

void IDEPlatformsDialog::uninstall()
{
    const IDEToolInfo *tool = selectedTool();
    char text[MESSAGE_MAX], title[256];
    CoreError err;
    if (!tool) {
        return;
    }
    snprintf(title, sizeof title, "Uninstall %s", tool->name);
    snprintf(text, sizeof text,
             "Remove %s from %s/%s? Files you added there stay.", tool->name,
             _tools->installDir(), tool->id);
    if (ask(title, text, UI_MESSAGE_YES_NO) != UI_COMMAND_YES) {
        return;
    }
    if (IDEToolInstall::uninstall(_tools->installDir(), *tool, &err) != CORE_STATUS_OK) {
        ask(title, err.message, UI_MESSAGE_OK);
    }
    fillTools();
}

void IDEPlatformsDialog::useMine()
{
    const IDEToolInfo *tool = selectedTool();
    const IDEToolHost *host = tool ? IDETools::host(*tool) : NULL;
    char text[MESSAGE_MAX], title[256];
    UIString folder;
    CoreError err;
    if (!tool) {
        return;
    }
    snprintf(title, sizeof title, "Where is %s?", tool->name);
    if (!chooseFolder(title, &folder)) {
        return;
    }
    if (!_tools->rootHolds(*tool, folder.cStr())) {
        snprintf(text, sizeof text,
                 "%s has no %s/%s%s. Choose the folder %s is installed in.", folder.cStr(),
                 host ? host->bin : "?", IDETools::program(*tool), IDETools::suffix(*tool),
                 tool->name);
        ask(title, text, UI_MESSAGE_OK);
        return;
    }
    if (!_tools->setConfiguredPath(tool->id, folder.cStr(), &err)) {
        ask(title, err.message, UI_MESSAGE_OK);
    }
    fillTools();
}

void IDEPlatformsDialog::forget()
{
    const IDEToolInfo *tool = selectedTool();
    CoreError err;
    if (tool && !_tools->setConfiguredPath(tool->id, "", &err)) {
        ask(tool->name, err.message, UI_MESSAGE_OK);
    }
    fillTools();
}

/* Whether every file of the catalog was read; else how many were left out and why the
 * first was. */
void IDEPlatformsDialog::showCatalog()
{
    const UIStringList &problems = IDECatalog::instance().problems();
    char text[MESSAGE_MAX];
    if (problems.count() == 0) {
        snprintf(text, sizeof text, "Every file read");
    } else {
        snprintf(text, sizeof text, "%d %s left out: %s", problems.count(),
                 problems.count() == 1 ? "file" : "files", problems.at(0).cStr());
    }
    _catalog->setText(text);
    _catalogProblems->setEnabled(problems.count() > 0);
}

/* Every problem of the catalog, a line each. */
void IDEPlatformsDialog::catalogProblems()
{
    const UIStringList &problems = IDECatalog::instance().problems();
    CoreStrBuf text;
    core_strbuf_init(&text);
    core_strbuf_append_cstr(&text, "These files of the catalog were left out:\n");
    for (int i = 0; i < problems.count(); i++) {
        core_strbuf_append_fmt(&text, "\n%s", problems.at(i).cStr());
    }
    ask("Catalog problems", core_strbuf_cstr(&text), UI_MESSAGE_OK);
    core_strbuf_fini(&text);
}

/* ---- Events ------------------------------------------------------------------------ */

bool IDEPlatformsDialog::onNotify(const UINotification &n)
{
    static const struct {
        const char *command;
        void (IDEPlatformsDialog::*run)();
    } ACTIONS[] = {
        { CMD_INSTALL, &IDEPlatformsDialog::startInstall },
        { CMD_UNINSTALL, &IDEPlatformsDialog::uninstall },
        { CMD_MINE, &IDEPlatformsDialog::useMine },
        { CMD_FORGET, &IDEPlatformsDialog::forget },
        { CMD_CATALOG, &IDEPlatformsDialog::catalogProblems },
    };
    size_t i;
    if (n.kind == UI_NOTIFY_CHANGED && n.source == _platforms) {
        fillTools();
        return true;
    }
    if (n.kind == UI_NOTIFY_CHANGED && (n.source == _toolList || n.source == _libraryList)) {
        _libraryChosen = n.source == _libraryList;
        (_libraryChosen ? _toolList : _libraryList)->setSelected(-1);
        showTool();
        return true;
    }
    for (i = 0; n.kind == UI_NOTIFY_COMMAND && i < CORE_ARRAY_COUNT(ACTIONS); i++) {
        if (n.command == UICommandId(ACTIONS[i].command)) {
            (this->*ACTIONS[i].run)();
            return true;
        }
    }
    return UIDialog::onNotify(n);
}

void IDEPlatformsDialog::onTimer(UITimer &timer)
{
    CORE_UNUSED(timer);
    showProgress();
}

void IDEPlatformsDialog::installFinished(IDEToolInstall &installation, const CoreError &error)
{
    char title[256];
    _timer.stop();
    snprintf(title, sizeof title, "Install %s", installation.tool()->name);
    fillTools();
    if (error.code == CORE_STATUS_OK) {
        offerNeeded(*installation.tool());
    } else if (error.code != CORE_STATUS_CANCELLED) {
        ask(title, error.message, UI_MESSAGE_OK);
    }
}

void IDEPlatformsDialog::offerNeeded(const IDEToolInfo &installed)
{
    const IDELibrary *library = installed.library ? IDELibraries::find(installed.id) : NULL;
    char why[MESSAGE_MAX];
    for (const char *const *need = library ? library->needs : NULL; need && *need; need++) {
        const IDELibrary *needed = IDELibraries::find(*need);
        IDEToolLocation   at;
        if (needed != NULL && !_tools->locate(*needed->tool, &at, NULL)) {
            snprintf(why, sizeof why, "%s needs %s, which is not installed.", installed.name,
                     needed->name);
            select(*needed->tool);
            install(*needed->tool, why);
            return;
        }
    }
}

bool IDEPlatformsDialog::canEnd(UICommandId result)
{
    char text[MESSAGE_MAX];
    if (!_install.running()) {
        return UIDialog::canEnd(result);
    }
    snprintf(text, sizeof text, "%s is being installed. Cancel the installation?",
             _install.tool()->name);
    if (ask("Platforms and tools", text, UI_MESSAGE_YES_NO) != UI_COMMAND_YES) {
        return false;
    }
    _install.cancel();
    return true;
}

UICommandId IDEPlatformsDialog::ask(const char *title, const char *text, unsigned buttons)
{
    return UIMessageBox::show(this, title, text, buttons);
}

bool IDEPlatformsDialog::chooseFolder(const char *title, UIString *folder)
{
    UIFileDialog chooser(UIFileDialog::MODE_FOLDER, title);
    if (chooser.exec(this) != UI_COMMAND_OK) {
        return false;
    }
    *folder = chooser.path();
    return true;
}
