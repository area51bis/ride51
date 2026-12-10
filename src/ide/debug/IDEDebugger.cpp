#include "ide/debug/IDEDebugger.h"

#include "core/path.h"
#include "core/str.h"
#include "ide/build/IDELibraries.h"
#include "ide/debug/IDEEvaluateDialog.h"
#include "plat/fs.h"
#include "ui/UIApplication.h"
#include "ui/widgets/UIInputDialog.h"
#include "ui/widgets/UIMessageBox.h"

#include <stdio.h>
#include <string.h>

/* Every command: id, label, shortcut, action and when it can run. */
struct IDEDebugger::Command {
    const char *id;
    const char *label;
    PlatKey     key;
    uint32_t    modifiers;
    void (IDEDebugger::*run)();
    bool (IDEDebugger::*enabled)() const;
};

#define F_KEY(n) PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_F##n)

const IDEDebugger::Command IDEDebugger::COMMANDS[] = {
    { "run.run", "&Run", F_KEY(10), PLAT_MOD_SHIFT, &IDEDebugger::runRun,
      &IDEDebugger::canRun },
    { "run.debug", "&Debug", F_KEY(9), PLAT_MOD_SHIFT, &IDEDebugger::runDebug,
      &IDEDebugger::canRun },
    { "run.resume", "Resume pro&gram", F_KEY(9), 0, &IDEDebugger::runResumeOrStart,
      &IDEDebugger::canResume },
    { "run.pause", "&Pause", PLAT_KEY_NONE, 0, &IDEDebugger::runPause, &IDEDebugger::running },
    { "run.stop", "&Stop", F_KEY(2), PLAT_MOD_CTRL, &IDEDebugger::runStop,
      &IDEDebugger::active },
    { "run.stepInto", "Step &into", F_KEY(7), 0, &IDEDebugger::runStepInto,
      &IDEDebugger::canStep },
    { "run.stepOver", "Step &over", F_KEY(8), 0, &IDEDebugger::runStepOver,
      &IDEDebugger::canStep },
    { "run.stepOut", "Step o&ut", F_KEY(8), PLAT_MOD_SHIFT, &IDEDebugger::runStepOut,
      &IDEDebugger::stopped },
    { "run.runToCursor", "Run to &cursor", F_KEY(4), 0, &IDEDebugger::runRunToCursor,
      &IDEDebugger::canRunToCursor },
    { "run.toggleBreakpoint", "Toggle &breakpoint", F_KEY(8), PLAT_MOD_CTRL,
      &IDEDebugger::runToggleBreakpoint, &IDEDebugger::canToggle },
    { "run.editBreakpoint", "&Edit breakpoint...", F_KEY(8), PLAT_MOD_CTRL | PLAT_MOD_SHIFT,
      &IDEDebugger::runEditBreakpoint, &IDEDebugger::canEditBreakpoint },
    { "run.newDataBreakpoint", "&Data breakpoint...", PLAT_KEY_NONE, 0,
      &IDEDebugger::runNewDataBreakpoint, &IDEDebugger::always },
    { "run.newPortBreakpoint", "I/O &port breakpoint...", PLAT_KEY_NONE, 0,
      &IDEDebugger::runNewPortBreakpoint, &IDEDebugger::always },
    { "run.newInterruptBreakpoint", "&Interrupt breakpoint...", PLAT_KEY_NONE, 0,
      &IDEDebugger::runNewInterruptBreakpoint, &IDEDebugger::always },
    { "run.breakOnChange", "Break when value &changes", PLAT_KEY_NONE, 0,
      &IDEDebugger::runBreakOnChange, &IDEDebugger::canBreakOnChange },
    { "run.removeAllBreakpoints", "Remove a&ll breakpoints", F_KEY(9),
      PLAT_MOD_CTRL | PLAT_MOD_SHIFT, &IDEDebugger::runRemoveAllBreakpoints,
      &IDEDebugger::hasBreakpoints },
    /* the Breakpoints panel's own */
    { "run.goToBreakpoint", "&Go to source", PLAT_KEY_NONE, 0, &IDEDebugger::runGoToBreakpoint,
      &IDEDebugger::onBreakpoint },
    { "run.enableBreakpoint", "&Enable or disable", PLAT_KEY_NONE, 0,
      &IDEDebugger::runEnableBreakpoint, &IDEDebugger::canEditBreakpoint },
    { "run.removeBreakpoint", "&Remove breakpoint", PLAT_KEY_NONE, 0,
      &IDEDebugger::runRemoveBreakpoint, &IDEDebugger::canEditBreakpoint },
    { "run.enableAllBreakpoints", "Ena&ble all breakpoints", PLAT_KEY_NONE, 0,
      &IDEDebugger::runEnableAllBreakpoints, &IDEDebugger::hasBreakpoints },
    { "run.disableAllBreakpoints", "&Disable all breakpoints", PLAT_KEY_NONE, 0,
      &IDEDebugger::runDisableAllBreakpoints, &IDEDebugger::hasBreakpoints },
    { "run.arguments", "&Arguments...", PLAT_KEY_NONE, 0, &IDEDebugger::runArguments,
      &IDEDebugger::hasProject },
    { "run.captureInput", "&Capture keyboard and mouse", 'g', PLAT_MOD_CTRL | PLAT_MOD_ALT,
      &IDEDebugger::runCaptureInput, &IDEDebugger::canCapture },
    { "run.releaseInput", "Re&lease keyboard and mouse",
      PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_RCTRL), 0, &IDEDebugger::runReleaseInput,
      &IDEDebugger::captured },
    { "run.addToWatches", "Add to &Watches", PLAT_KEY_NONE, 0, &IDEDebugger::runAddToWatches,
      &IDEDebugger::canAddToWatches },
    { "run.addWatch", "Add &watch...", F_KEY(7), PLAT_MOD_CTRL, &IDEDebugger::runAddWatch,
      &IDEDebugger::always },
    { "run.evaluate", "&Evaluate/Modify...", PLAT_KEY_NONE, 0, &IDEDebugger::runEvaluate,
      &IDEDebugger::stopped },
    /* the Variables' and Watches' own (their keys while they have the focus) */
    { "run.setValue", "Set &value...", PLAT_KEY_NONE, 0, &IDEDebugger::runSetValue,
      &IDEDebugger::canSetValue },
    { "run.newWatch", "&New watch...", PLAT_KEY_NONE, 0, &IDEDebugger::runNewWatch,
      &IDEDebugger::always },
    { "run.editWatch", "&Edit watch...", PLAT_KEY_NONE, 0, &IDEDebugger::runEditWatch,
      &IDEDebugger::onWatch },
    { "run.removeWatch", "&Remove watch", PLAT_KEY_NONE, 0, &IDEDebugger::runRemoveWatch,
      &IDEDebugger::onWatch },
};

#define SCANCODE_KEY(name) PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_##name)

static const IDEPanelKey VARIABLES_KEYS[] = {
    { SCANCODE_KEY(F2), 0, "run.setValue" },
    { F_KEY(7), PLAT_MOD_CTRL, "run.addWatch" },
    { PLAT_KEY_NONE, 0, "run.breakOnChange" },
};

static const IDEPanelKey BREAKPOINTS_KEYS[] = {
    { SCANCODE_KEY(RETURN), 0, "run.goToBreakpoint" },
    { SCANCODE_KEY(F2), 0, "run.editBreakpoint" },
    { ' ', 0, "run.enableBreakpoint" },
    { SCANCODE_KEY(DELETE), 0, "run.removeBreakpoint" },
    { PLAT_KEY_NONE, 0, "run.enableAllBreakpoints" },
    { PLAT_KEY_NONE, 0, "run.disableAllBreakpoints" },
    { F_KEY(9), PLAT_MOD_CTRL | PLAT_MOD_SHIFT, "run.removeAllBreakpoints" },
};

/* F2 edits a watch on its line, sets a value on the lines below it (IntelliJ's) */
static const IDEPanelKey WATCHES_KEYS[] = {
    { SCANCODE_KEY(INSERT), 0, "run.newWatch" },
    { SCANCODE_KEY(F2), 0, "run.editWatch" },
    { SCANCODE_KEY(F2), 0, "run.setValue" },
    { SCANCODE_KEY(DELETE), 0, "run.removeWatch" },
    { PLAT_KEY_NONE, 0, "run.breakOnChange" },
};

/* Enter and a double click on a value without parts, as F2 */
static const char *const VARIABLES_ACTIVATE[] = { "run.setValue" };
static const char *const WATCHES_ACTIVATE[] = { "run.editWatch", "run.setValue" };

enum { ARGUMENT_CHARS = 48, ARGUMENT_MAX = 126 };   /* a DOS command tail holds 126 */
enum { EXPRESSION_CHARS = 48, EXPRESSION_MAX = 200 };

static const char *const MAIN_NAMES[] = { "main_", "_main", "main" };

/* Not a debugger's: a stop for one run only (at main, at the cursor). */
static const uint32_t TEMPORARY_BREAKPOINT = 0xFFFFFFFFu;
/* Not a debugger's: where a DOS extender starts its program (IDEExtender). */
static const uint32_t EXTENDER_BREAKPOINT = 0xFFFFFFFEu;

IDEDebugger::IDEDebugger(IDEDocuments *documents, IDEBuilder *builder, UIDockArea *dock,
                         UICommandTable &commands, AppLoop *loop)
    : _documents(documents), _builder(builder), _dock(dock), _session(loop),
      _cpu(new IDECpuPanel()), _disassembly(new IDEDisassemblyPanel()),
      _memory(new IDEMemoryPanel()), _debugPanel(new IDEDebugPanel()),
      _variables(_debugPanel->variables()), _callStack(_debugPanel->callStack()),
      _watches(_debugPanel->watches()),
      _breakpointsPanel(new IDEBreakpointsPanel()),
      _run(new IDERunPanel()), _screen(new IDEScreenPanel()), _application(NULL),
      _commands(&commands),
      _after(AFTER_NOTHING), _starts(0), _rerun(AFTER_NOTHING), _startGoal(START_FREE),
      _starting(false), _temporary(false), _temporaryWhy("at a breakpoint"),
      _cursorInDisassembly(false), _cursorLine(0), _lineStep(false), _stepOut(false),
      _stepFile(-1), _stepLine(0),
      _stepRounds(0), _stepOver(false), _frame(0), _framesStop(0),
      _values(commands, &_session, this, dock), _evaluating(NULL),
      _tracedPosted(false)
{
    size_t i;
    core_array_init(&_followers, sizeof(Follower *));
    core_array_init(&_sent, sizeof(uint32_t));
    core_array_init(&_extenderCode, 1);
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        commands.add(COMMANDS[i].id, COMMANDS[i].label,
                     UIShortcut(COMMANDS[i].key, COMMANDS[i].modifiers), this);
    }
    commands.setIcon("run.run", UI_ICON_RUN);
    commands.setIcon("run.debug", UI_ICON_DEBUG);
    commands.setIcon("run.stop", UI_ICON_STOP);
    commands.setIcon("run.pause", UI_ICON_PAUSE);
    commands.setIcon("run.resume", UI_ICON_RESUME);
    _run->setShortcut(UIShortcut('5', PLAT_MOD_ALT));
    {   /* the debugger's panels show when a session needs them (IntelliJ's) */
        UIDockPanel *const later[] = { _run, _debugPanel, _breakpointsPanel, _cpu,
                                       _disassembly, _memory, _screen };
        for (i = 0; i < CORE_ARRAY_COUNT(later); i++) {
            later[i]->setShownByDefault(false);
        }
    }
    _dock->addPanel(_run);
    _variables->setCommands(&commands, VARIABLES_KEYS, (int)CORE_ARRAY_COUNT(VARIABLES_KEYS));
    _watches->setCommands(&commands, WATCHES_KEYS, (int)CORE_ARRAY_COUNT(WATCHES_KEYS));
    _variables->setActivate(VARIABLES_ACTIVATE, (int)CORE_ARRAY_COUNT(VARIABLES_ACTIVATE));
    _watches->setActivate(WATCHES_ACTIVATE, (int)CORE_ARRAY_COUNT(WATCHES_ACTIVATE));
    _variables->setFormats(_values.formats(IDE_VIEW_VARIABLES));
    _variables->setMenus(&_values, IDE_VALUE_IN_PANEL);
    _watches->setFormats(_values.formats(IDE_VIEW_WATCHES));
    _watches->setMenus(&_values, IDE_VALUE_IN_WATCHES);
    _cpu->setFormats(_values.formats(IDE_VIEW_REGISTERS));
    _cpu->setMenus(&_values);
    _callStack->setListener(this);
    _dock->addPanel(_debugPanel);
    _breakpointsPanel->setCommands(&commands, BREAKPOINTS_KEYS,
                                   (int)CORE_ARRAY_COUNT(BREAKPOINTS_KEYS));
    _dock->addPanel(_breakpointsPanel);
    _cpu->setListener(this);
    _dock->addPanel(_cpu);
    _dock->addPanel(_disassembly);
    _dock->addPanel(_memory);
    _screen->setWorkspace(_builder->workspace());
    _screen->setListener(this);
    _dock->addPanel(_screen);   /* hidden until a program shows in it */
    _documents->addListener(this);
    for (i = 0; i < (size_t)_documents->count(); i++) {
        _documents->page((int)i)->editor()->setGutterListener(this);
        follow(_documents->page((int)i));
    }
    _builder->workspace()->addStateClient(this);
}

UIMenu *IDEDebugger::createMenu(const char *title) const
{
    UIMenu *run = new UIMenu(title);
    UIMenu *add = new UIMenu("&New breakpoint");
    static const char *const ITEMS[] = {
        "run.run", "run.debug", "run.resume", "run.pause", "run.stop", NULL,
        "run.stepInto", "run.stepOver", "run.stepOut", "run.runToCursor", NULL,
        "run.toggleBreakpoint", "", "run.editBreakpoint", "run.removeAllBreakpoints",
        "ui.panel.breakpoints", NULL,
        "run.addWatch", "run.evaluate", NULL,
        "run.captureInput", NULL,
        "run.arguments",
    };
    add->addCommand("run.newDataBreakpoint");
    add->addCommand("run.newPortBreakpoint");
    add->addCommand("run.newInterruptBreakpoint");
    for (size_t i = 0; i < CORE_ARRAY_COUNT(ITEMS); i++) {
        if (ITEMS[i] == NULL) {
            run->addSeparator();
        } else if (ITEMS[i][0] == '\0') {   /* the submenu's place */
            run->addSubmenu(add);
        } else {
            run->addCommand(ITEMS[i]);
        }
    }
    return run;
}

IDEDebugger::~IDEDebugger()
{
    int d;
    _builder->workspace()->removeStateClient(this);
    _screen->setWorkspace(NULL);
    _documents->removeListener(this);
    for (d = 0; d < _documents->count(); d++) {
        _documents->page(d)->editor()->setGutterListener(NULL);
        unfollow(_documents->page(d));
    }
    core_array_fini(&_followers);
    core_array_fini(&_sent);
    core_array_fini(&_extenderCode);
}

const IDEDebugger::Command *IDEDebugger::find(UICommandId id)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        if (id == COMMANDS[i].id) {
            return &COMMANDS[i];
        }
    }
    return NULL;
}

bool IDEDebugger::commandEnabled(UICommandId id)
{
    const Command *c = find(id);
    return c && (this->*c->enabled)();
}

bool IDEDebugger::commandReplaces(UICommandId id) const
{
    const Command *c = find(id);
    return id == UICommandId("run.resume") ? stopped() : c && (this->*c->enabled)();
}

void IDEDebugger::commandExecute(UICommandId id)
{
    const Command *c = find(id);
    if (c && (this->*c->enabled)()) {
        (this->*c->run)();
    }
}

bool IDEDebugger::canStart() const
{
    return hasProject() && !_session.active() && _after == AFTER_NOTHING &&
           !_builder->build().running();
}

bool IDEDebugger::inDisassembly() const
{
    return _disassembly->view()->hasFocus();
}

bool IDEDebugger::canToggle() const
{
    RdpAddress a;
    if (inDisassembly()) {
        return _session.debugging() && _disassembly->addressAtCursor(&a);
    }
    return hasSource();
}

bool IDEDebugger::hasSource() const
{
    return _documents->current() != NULL && _documents->current()->hasPath();
}

/* ---- Arguments ------------------------------------------------------------------ */

void IDEDebugger::programArguments(UIString *out) const
{
    IDEResolvedConfig config;
    if (!hasProject()) {
        out->set("");
        return;
    }
    _builder->workspace()->resolve(&config);
    out->set(config.string("run.arguments"));
}

void IDEDebugger::runArguments()
{
    IDEWorkspace *workspace = _builder->workspace();
    UIString      text;
    programArguments(&text);
    UIInputDialog ask("Program arguments", "&Arguments:", text.cStr(), ARGUMENT_CHARS,
                      ARGUMENT_MAX);
    if (ask.exec(_dock) != UI_COMMAND_OK) {
        return;
    }
    CoreError err;
    core_error_clear(&err);
    if (!workspace->setSetting("run.arguments", ask.text().cStr(), &err)) {
        UIMessageBox::show(_dock, "Program arguments", err.message, UI_MESSAGE_OK);
    }
}

/* ---- Watches and values ---------------------------------------------------------- */

/* The value panel with the focus, or NULL. */
IDEValuePanel *IDEDebugger::valuePanel() const
{
    if (_variables->tree()->hasFocus()) {
        return _variables;
    }
    if (_evaluating != NULL && _evaluating->result()->tree()->hasFocus()) {
        return _evaluating->result();
    }
    return _watches->tree()->hasFocus() ? (IDEValuePanel *)_watches : NULL;
}

bool IDEDebugger::canSetValue() const
{
    IDEValueRef v;
    return stopped() && _values.current(&v) && v.settable;
}

/* The row chosen in Variables or Watches with the focus, or the register at the CPU panel's
 * cursor (a watch's own line cannot be set: F2 edits it). */
bool IDEDebugger::focusedValue(IDEValueRef *out, IDEValuePanel **panel) const
{
    IDEValuePanel *p = valuePanel();
    *panel = p;
    if (p != NULL) {
        if (!p->valueAt(p->currentRow(), out)) {
            return false;
        }
        out->settable = out->settable && !(p == _watches && p->isRootLine(p->currentRow()));
        return true;
    }
    return _cpu->view()->hasFocus() && _cpu->valueAtCursor(out);
}

bool IDEDebugger::onWatch() const
{
    return _watches->tree()->hasFocus() && _watches->watchAtCursor() >= 0 &&
           _watches->isRootLine(_watches->currentRow());
}

/* What Add watch offers: the value on the line of Variables or Watches, else what the editor
 * has at its cursor (its selection on one line, the name with its members). */
void IDEDebugger::suggestedExpression(UIString *out) const
{
    IDEValueRef    value;
    IDEEditorPage *page = _documents->current();
    out->set("");
    if (_values.current(&value)) {
        *out = value.expression;
        return;
    }
    if (page == NULL) {
        return;
    }
    page->editor()->cursorExpression(out);
}

/* IntelliJ's Add to Watches: a value's (its context menu's), or what the editor has at its
 * cursor (the editor's context menu: the selection or the name with its members), added at
 * once. */
bool IDEDebugger::canAddToWatches() const
{
    UIString    expression;
    IDEValueRef value;
    if (_values.current(&value)) {
        return !value.expression.empty();
    }
    return _documents->current() != NULL &&
           _documents->current()->editor()->cursorExpression(&expression);
}

void IDEDebugger::runAddToWatches()
{
    UIString    expression;
    IDEValueRef value;
    if (_values.current(&value)) {
        expression = value.expression;
    } else {
        _documents->current()->editor()->cursorExpression(&expression);
    }
    addWatch(expression.cStr());
}

/* Asks for an expression (`title`, starting with `text`); false when cancelled or empty. */
bool IDEDebugger::askExpression(const char *title, const char *text, UIString *out)
{
    UIInputDialog ask(title, "&Expression:", text, EXPRESSION_CHARS, EXPRESSION_MAX);
    if (ask.exec(_dock) != UI_COMMAND_OK || ask.text().empty()) {
        return false;
    }
    out->set(ask.text().cStr());
    return true;
}

void IDEDebugger::addWatch(const char *expression)
{
    _watches->add(expression);
    saveState();
    _watches->update(_session, _frames, _frame);
    _dock->revealPanel(_debugPanel);
}

void IDEDebugger::runAddWatch()
{
    UIString suggested, expression;
    suggestedExpression(&suggested);
    if (askExpression("Add watch", suggested.cStr(), &expression)) {
        addWatch(expression.cStr());
    }
}

void IDEDebugger::runNewWatch()
{
    UIString expression;
    if (askExpression("New watch", "", &expression)) {
        addWatch(expression.cStr());
    }
}

void IDEDebugger::runEditWatch()
{
    int      i = _watches->watchAtCursor();
    UIString expression;
    if (askExpression("Edit watch", _watches->watch(i).cStr(), &expression)) {
        _watches->set(i, expression.cStr());
        _watches->refresh();
        saveState();
    }
}

void IDEDebugger::runRemoveWatch()
{
    _watches->remove(_watches->watchAtCursor());
    saveState();
    _watches->refresh();
}

/* After a value was set: the registers and memory again, in every panel. */
void IDEDebugger::valuesChanged()
{
    refreshFrames(true);
    updatePanels();
    markEditors();
    if (_evaluating != NULL) {
        _evaluating->evaluate();
    }
}

/* In its place, from the value as it shows: the row of Variables, Watches or Evaluate's result
 * (IntelliJ's), a register in the CPU panel (Visual Studio's); in a dialog in the tooltip,
 * which closes when its input would take the focus. */
void IDEDebugger::runSetValue()
{
    IDEValueRef    value;
    IDEValuePanel *panel = NULL;
    _values.current(&value, &panel);
    if (panel == NULL) {
        _cpu->editAtCursor();
        return;
    }
    if ((panel == _variables || panel == _watches ||
         (_evaluating != NULL && panel == _evaluating->result())) &&
        panel->editValue(panel->currentRow(), value.edit.cStr(), this)) {
        _settingValue = value.expression;
        return;
    }
    CoreStrBuf label;
    core_strbuf_init(&label);
    core_strbuf_append_fmt(&label, "New &value of %s:", value.expression.cStr());
    UIInputDialog ask("Set value", core_strbuf_cstr(&label), value.edit.cStr(),
                      EXPRESSION_CHARS, EXPRESSION_MAX);
    core_strbuf_fini(&label);
    if (ask.exec(_dock) == UI_COMMAND_OK) {
        setValue(value.expression.cStr(), ask.text().cStr());
    }
}

void IDEDebugger::rowEdited(UITreeNode *node, const char *text)
{
    UIString expression(_settingValue);
    CORE_UNUSED(node);
    setValue(expression.cStr(), text);
}

bool IDEDebugger::number(const char *text, int64_t *out, UIString *why)
{
    IDEExpression e;
    return stopped() && _frame < _frames.count() &&
           e.parse(text, &_session.symbols().variables(), why) &&
           e.evaluateNumber(_frames, _frame, out, why);
}

void IDEDebugger::setValue(const char *expression, const char *text)
{
    IDEExpression target;
    UIString      why;
    if (text[0] == '\0') {
        return;
    }
    if (!target.parse(expression, &_session.symbols().variables(), &why) ||
        !target.assign(_frames, _frame, text, &why)) {
        UIMessageBox::show(_dock, "Set value", why.cStr(), UI_MESSAGE_OK);
    }
    valuesChanged();
}

void IDEDebugger::runEvaluate()
{
    UIString suggested;
    suggestedExpression(&suggested);
    IDEEvaluateDialog dialog(_frames, _frame, suggested.cStr(),
                             _values.formats(IDE_VIEW_EVALUATE));
    dialog.result()->setMenus(&_values, IDE_VALUE_IN_PANEL);
    dialog.result()->setCommands(_commands, VARIABLES_KEYS, (int)CORE_ARRAY_COUNT(VARIABLES_KEYS));
    dialog.result()->setActivate(VARIABLES_ACTIVATE, (int)CORE_ARRAY_COUNT(VARIABLES_ACTIVATE));
    _evaluating = &dialog;
    UICommandId result = dialog.exec(_dock);
    _evaluating = NULL;
    UIString    expression(dialog.expression()->text().cStr());
    valuesChanged();
    if (result == IDE_COMMAND_WATCH && !expression.empty()) {
        addWatch(expression.cStr());
    }
}

/* ---- Starting ------------------------------------------------------------------- */

/* Builds, then runs (buildEnded). */
void IDEDebugger::start(bool debug)
{
    IDEResolvedConfig config;
    _after = debug ? AFTER_DEBUG : AFTER_RUN;
    programArguments(&_startArguments);
    _session.setProgramArguments(_startArguments.cStr());
    _builder->workspace()->resolve(&config);
    _session.setSettings(config);   /* what the emulator follows (zx.machine) */
    if (!_builder->buildActive(this)) {
        _after = AFTER_NOTHING;
    }
}

/* Appends a source of symbols to `sources` (none for an empty path); `from`: the source
 * its step built. */
static void addSource(CoreArray *sources, const UIString &path, const char *format,
                      const UIString &dir, const char *from = NULL)
{
    IDESymbolSource source;
    if (path.empty() || format == NULL) {
        return;
    }
    source.path = path.cStr();
    source.format = format;
    source.dir = dir.cStr();
    source.source = from;
    core_array_append(sources, &source);
}

void IDEDebugger::buildEnded(const IDEBuild &build)
{
    bool debug = _after == AFTER_DEBUG;
    const IDEToolchain *toolchain = build.toolchain();
    CoreArray sources;   /* IDESymbolSource */
    UIString why;
    CoreStrBuf line;
    _after = AFTER_NOTHING;
    if (build.state() != IDE_BUILD_SUCCEEDED) {
        return;
    }
    core_strbuf_init(&line);
    _run->clear();
    _dock->revealPanel(debug ? static_cast<UIDockPanel *>(_debugPanel) : _run);
    core_strbuf_append_fmt(&line, "%s %s", debug ? "Debugging" : "Running",
                           build.program().cStr());
    if (!_startArguments.empty()) {
        core_strbuf_append_fmt(&line, " %s", _startArguments.cStr());
    }
    _run->say(line.data);
    core_strbuf_fini(&line);
    _starting = debug;
    _edits.clear();   /* the build is of the text as it is now */
    if (!debug || !_extender.open(build.program().cStr())) {
        _extender.reset();
    }
    _session.setRelocating(_extender.state() == IDEExtender::NONE);
    {
        UIStringList objects, built;
        for (int i = 0; i < build.plan().count(); i++) {
            const IDEPlannedStep &step = build.plan().at(i);
            if (step.step->kind == IDE_STEP_COMPILE) {
                objects.add(step.output.cStr());
                built.add(step.source.cStr());
            }
        }
        _session.setSourceNames(objects, built);
    }
    {   /* the libraries of the catalog name their sources' directory as their files say
         * (RIDE51's: /ride51-tools/<library>/...) */
        UIStringList    prefixes, roots;
        IDEToolLocation at;
        for (int i = 0; i < IDELibraries::count(); i++) {
            const IDELibrary &library = IDELibraries::at(i);
            if (library.sources != NULL && _builder->tools().locate(*library.tool, &at, NULL)) {
                prefixes.add(library.sources);
                roots.add(at.root.cStr());
            }
        }
        _session.setSourceRoots(prefixes, roots);
    }
    /* the program's names and lines (from where its tools ran: the project's directory), then
     * the lines each source's step wrote (from where it ran) */
    core_array_init(&sources, sizeof(IDESymbolSource));
    addSource(&sources, build.symbols(), toolchain->symbolFormat, build.plan().dir());
    addSource(&sources, build.lines(), toolchain->lineFormat, build.plan().dir());
    for (int i = 0; i < build.plan().count(); i++) {
        const IDEPlannedStep &step = build.plan().at(i);
        addSource(&sources, step.lines, toolchain->lineFormat, step.workingDir,
                  step.source.cStr());
    }
    bool started = _session.start(toolchain->platform, build.program().cStr(), debug,
                                  (const IDESymbolSource *)sources.data, (unsigned)sources.count,
                                  this, &why);
    core_array_fini(&sources);
    _starts += started;
    if (!started) {
        _run->say(why.cStr(), UI_ROLE_DIAG_ERROR);
        _starting = false;
    } else if (_session.hasScreen()) {   /* its screen: shown, and its keys when it only runs */
        _screen->started();
        _screen->update(_session);
        if (debug) {
            _dock->revealPanel(_screen);
        } else {
            _dock->activatePanel(_screen);
        }
    }
}

void IDEDebugger::debugScreen(IDEDebugSession &session)
{
    _screen->update(session);
}

bool IDEDebugger::canCapture() const
{
    return _application != NULL && _session.hasScreen() && _session.active();
}

bool IDEDebugger::captured() const
{
    return _application != NULL && _application->inputCaptor() != NULL;
}

/* Ctrl+Alt+G (QEMU's): every key and the mouse to the screen, or back. */
void IDEDebugger::runCaptureInput()
{
    if (captured()) {
        _application->releaseInput();
        return;
    }
    _dock->activatePanel(_screen);
    if (!_application->captureInput(_screen->view())) {
        UIMessageBox::show(_dock, "Capture",
                           "The keyboard and the mouse could not be captured: another program "
                           "holds them.", UI_MESSAGE_OK);
    }
}

void IDEDebugger::runReleaseInput()
{
    _application->releaseInput();
}

void IDEDebugger::runRun()
{
    runOrRestart(false);
}

void IDEDebugger::runDebug()
{
    runOrRestart(true);
}

/* IntelliJ's Run and Debug: while the program runs, it ends and starts again (Borland's: on
 * from a stop) */
void IDEDebugger::runOrRestart(bool debug)
{
    if (stopped()) {
        runResume();
    } else if (_session.active()) {
        restart(debug ? AFTER_DEBUG : AFTER_RUN);
    } else {
        if (debug) {
            _startGoal = START_FREE;
        }
        start(debug);
    }
}

/* Resume program with nothing running starts debugging, as Debug (F7 and F8 start it too) */
void IDEDebugger::runResumeOrStart()
{
    if (stopped()) {
        runResume();
    } else {
        _startGoal = START_FREE;
        start(true);
    }
}

void IDEDebugger::restart(After again)
{
    _rerun = again;
    _session.stop();   /* it starts again once it has ended (debugStateChanged) */
}

/* a machine setting chosen in the Screen panel's row: the program started again as it was */
void IDEDebugger::screenSettingChanged()
{
    restart(_session.debugging() ? AFTER_DEBUG : AFTER_RUN);
}

/* IntelliJ's Resume program: on from the stop, to the next breakpoint. */
void IDEDebugger::runResume()
{
    _lineStep = false;
    _session.go(RDP_GO_RUN);
}

/* Where the cursor is: the Disassembly's instruction, or the first code of the editor's line
 * (or the first line with code after it) when the program's lines are known. */
bool IDEDebugger::cursorAddress(RdpAddress *out) const
{
    int file, actual;
    if (_cursorInDisassembly) {
        *out = _cursorAt;
        return true;
    }
    file = _session.symbols().fileOf(_cursorPath.cStr());
    return file >= 0 && _session.symbols().addressOf(file, _cursorLine, out, &actual);
}

/* Borland's Go to cursor (IntelliJ's Run to cursor): runs to the cursor's line or
 * instruction, at once while stopped, else from the start of a debugging session; any stop
 * on the way ends it. */
void IDEDebugger::runRunToCursor()
{
    RdpAddress to;
    _cursorInDisassembly = inDisassembly() && _disassembly->addressAtCursor(&_cursorAt);
    if (!_cursorInDisassembly) {
        IDEEditorPage *page = _documents->current();
        _cursorPath = page->path();
        _cursorLine = page->editor()->cursor().line + 1;
    }
    if (!stopped()) {
        _startGoal = START_CURSOR;
        start(true);
        return;
    }
    if (!cursorAddress(&to)) {
        _run->say("No code at the cursor's line", UI_ROLE_DIAG_WARNING);
        return;
    }
    _lineStep = false;
    _temporaryWhy = "at the cursor";
    sendBreakpoints(true, to);
    _session.go(RDP_GO_RUN);
}

bool IDEDebugger::canRunToCursor() const
{
    if (inDisassembly()) {
        RdpAddress a;
        return stopped() && _disassembly->addressAtCursor(&a);
    }
    return hasSource() && (stopped() || canStart());
}

void IDEDebugger::step(RdpGoalKind kind)
{
    if (!stopped()) {
        _startGoal = START_MAIN;
        start(true);
        return;
    }
    if ((kind == RDP_GO_STEP_INTO || kind == RDP_GO_STEP_OVER) && !inDisassembly() &&
        goByLine(kind == RDP_GO_STEP_OVER)) {
        return;
    }
    /* out: on out of a trampoline it returns into (lineStepGoesOn) */
    _stepOut = kind == RDP_GO_STEP_OUT;
    _lineStep = _stepOut && !inDisassembly();
    _stepRounds = 0;
    _session.go(kind);
}

/* Steps the line where the program stopped, if it has one. */
bool IDEDebugger::goByLine(bool over)
{
    const IDESourceLine *l = _session.symbols().lineAt(_session.position());
    RdpRange ranges[64];
    unsigned n;
    if (l == NULL) {
        return false;
    }
    n = _session.symbols().rangesOf(l->file, l->line, ranges, 64);
    if (n == 0) {
        return false;
    }
    _lineStep = true;
    _stepOut = false;
    _stepFile = l->file;
    _stepLine = l->line;
    _stepOver = over;
    _stepRounds = 0;
    return _session.go(over ? RDP_GO_STEP_RANGE_OVER : RDP_GO_STEP_RANGE, ranges, n);
}

/* Whether the program stopped in a function's prologue (its frame not set up yet); the code
 * from there to where the frame is ready in *out. */
bool IDEDebugger::inPrologue(RdpRange *out) const
{
    const IDEVariables &v = _session.symbols().variables();
    const RdpAddress    at = _session.symbols().own(_session.position());
    int                 f = v.functionOf(v.scopeAt(at));
    if (f < 0 || v.scope(f).ready == 0 || at.offset >= v.scope(f).low.offset + v.scope(f).ready) {
        return false;
    }
    out->start = at;
    out->length = v.scope(f).low.offset + v.scope(f).ready - at.offset;
    return true;
}

/* A step by lines stopped: true if it goes on (out of code without lines,
 * or back in the middle of the line it stepped). */
bool IDEDebugger::lineStepGoesOn()
{
    const IDESourceLine *l = _session.symbols().lineAt(_session.position());
    RdpRange ranges[64];
    unsigned n;
    if (!_lineStep || _session.stopReason() != RDP_STOP_STEP || ++_stepRounds > 64) {
        _lineStep = false;
        return false;
    }
    if (_stepOut) {   /* out into a trampoline (z51's back from a bank): on out of it */
        _lineStep = _session.symbols().trampolineAt(_session.position()) != NULL;
        return _lineStep && _session.go(RDP_GO_STEP_OUT);
    }
    if (l == NULL && !_stepOver && _session.symbols().trampolineAt(_session.position())) {
        /* a trampoline (z51's into a bank): on to the function it leads to, its body */
        RdpAddress to = _session.symbols().trampolineAt(_session.position())->to;
        const IDEVariables &v = _session.symbols().variables();
        int f = v.functionOf(v.scopeAt(to));
        if (f >= 0 && rdp_address_same(v.scope(f).low, to)) {
            to.offset += v.scope(f).ready;
        }
        _temporaryWhy = "after the step";
        sendBreakpoints(true, to);
        return _session.go(RDP_GO_RUN);
    }
    if (l == NULL) {
        return _session.go(RDP_GO_STEP_OUT);   /* the library: back to the caller */
    }
    if (inPrologue(&ranges[0])) {
        /* into a function: on to its body, to where the frame is ready, as one run (stepping
         * over the prologue's calls would wait for each to return at its own depth, and
         * z88dk's l_debug_push_frame returns a word deeper: it keeps the frame pointer) */
        RdpAddress body = ranges[0].start;
        body.offset += ranges[0].length;
        _temporaryWhy = "after the step";
        sendBreakpoints(true, body);
        return _session.go(RDP_GO_RUN);
    }
    if (l->file == _stepFile && l->line == _stepLine) {
        n = _session.symbols().rangesOf(l->file, l->line, ranges, 64);
        /* the rest of the line, as asked: over its calls or into them */
        return n > 0 && _session.go(_stepOver ? RDP_GO_STEP_RANGE_OVER : RDP_GO_STEP_RANGE,
                                    ranges, n);
    }
    _lineStep = false;
    return false;
}

/* ---- Breakpoints ------------------------------------------------------------------ */

/* The breakpoints' hits, as the emulator counted them (in the order they were sent). */
void IDEDebugger::readHits()
{
    uint32_t hits[MAX_HITS];
    unsigned n = 0;
    if (_session.client() == NULL ||
        rdp_client_hits(_session.client(), hits, MAX_HITS, &n, NULL) != CORE_STATUS_OK) {
        return;
    }
    for (unsigned k = 0; k < n && k < _sent.count; k++) {
        int i = _breakpoints.find(*CORE_ARRAY_AT(&_sent, uint32_t, k));
        if (i >= 0) {
            _breakpoints.edit(i).hits = hits[k];
        }
    }
}

/* Places the breakpoints in the program debugged (or last debugged). */
void IDEDebugger::placeBreakpoints()
{
    _breakpoints.place(_session.symbols(), _edits, _frames, _session.description());
}

void IDEDebugger::sendBreakpoints(bool withTemporary, const RdpAddress &temporary)
{
    sendBreakpoints(withTemporary, rdp_break_exec(temporary));
}

void IDEDebugger::sendBreakpoints(bool withTemporary, const RdpBreak &temporary)
{
    CoreArray all;
    core_array_init(&all, sizeof(RdpBreakpoint));
    _breakpoints.collect(&all, _session.description());
    if (_extender.state() == IDEExtender::STARTING ||
        _extender.state() == IDEExtender::ENTERING) {
        /* before the program is found only those that need no symbols: ports, interrupts */
        size_t kept = 0;
        for (size_t i = 0; i < all.count; i++) {
            RdpBreakpoint *b = CORE_ARRAY_AT(&all, RdpBreakpoint, i);
            int k = _breakpoints.find(b->id);
            IDEBreakpointKind kind = k >= 0 ? _breakpoints.at(k).kind : IDE_BREAK_LINE;
            if (kind == IDE_BREAK_PORT || kind == IDE_BREAK_INTERRUPT) {
                *CORE_ARRAY_AT(&all, RdpBreakpoint, kept++) = *b;
            }
        }
        core_array_resize(&all, kept);
    }
    if (_extender.state() == IDEExtender::ENTERING) {
        RdpBreakpoint *r = (RdpBreakpoint *)core_array_push(&all);
        r->id = EXTENDER_BREAKPOINT;
        r->b = rdp_break_exec(_session.position());
        r->b.kind = RDP_BREAK_MODE;
        r->b.condition = CORE_ARRAY_DATA(&_extenderCode, const uint8_t);
        r->b.condition_size = (uint32_t)_extenderCode.count;
    }
    if (withTemporary) {
        RdpBreakpoint *r = (RdpBreakpoint *)core_array_push(&all);
        r->id = TEMPORARY_BREAKPOINT;
        r->b = temporary;
    }
    _temporary = withTemporary;
    core_array_clear(&_sent);
    for (size_t i = 0; i < all.count; i++) {
        core_array_append(&_sent, &CORE_ARRAY_AT(&all, RdpBreakpoint, i)->id);
    }
    if (_session.debugging()) {
        _session.setBreakpoints((const RdpBreakpoint *)all.data, (unsigned)all.count);
    }
    core_array_fini(&all);
}

void IDEDebugger::toggleLine(const char *path, int line)
{
    _breakpoints.toggleLine(path, line);
    placeBreakpoints();
}

void IDEDebugger::runToggleBreakpoint()
{
    RdpAddress at;
    if (inDisassembly()) {
        UIString symbol;
        if (!_disassembly->addressAtCursor(&at)) {
            return;
        }
        _session.symbols().describe(at, &symbol);
        _breakpoints.toggleAddress(at, symbol.cStr(), _session.symbols());
    } else {
        IDEEditorPage *page = _documents->current();
        toggleLine(page->path().cStr(), page->editor()->cursor().line + 1);
    }
    breakpointsChanged();
}

void IDEDebugger::breakpointsChanged()
{
    RdpAddress none;
    memset(&none, 0, sizeof(none));
    sendBreakpoints(false, none);
    markEditors();
    updatePanels();
    saveState();
}

/* The breakpoint Edit breakpoint, Enable or disable and Remove act on: the Breakpoints panel's,
 * the Disassembly's instruction's, the editor's line's; -1 for none. */
int IDEDebugger::breakpointToEdit() const
{
    RdpAddress at;
    if (_breakpointsPanel->active()) {
        return _breakpointsPanel->atCursor();
    }
    if (inDisassembly()) {
        return _disassembly->addressAtCursor(&at) ? _breakpoints.findAddress(at, _session.symbols())
                                                  : -1;
    }
    IDEEditorPage *page = _documents->current();
    return page != NULL && page->hasPath()
               ? _breakpoints.findLine(page->path().cStr(), page->editor()->cursor().line + 1)
               : -1;
}

bool IDEDebugger::canEditBreakpoint() const
{
    return breakpointToEdit() >= 0;
}

/* Its settings asked for (IDEBreakpointDialog); false when cancelled. */
bool IDEDebugger::editBreakpoint(int i, const char *title)
{
    IDEBreakpointDialog dialog(_breakpoints.edit(i), title, _session.description());
    if (dialog.exec(_dock) != UI_COMMAND_OK) {
        return false;
    }
    placeBreakpoints();
    breakpointsChanged();
    return true;
}

void IDEDebugger::runEditBreakpoint()
{
    editBreakpoint(breakpointToEdit(), "Edit breakpoint");
}

/* A new breakpoint of `kind`, kept if its dialog ends with OK. */
void IDEDebugger::newBreakpoint(IDEBreakpointKind kind, const char *title, const char *what)
{
    int i = _breakpoints.add(kind);
    _breakpoints.edit(i).expression.set(what);
    if (!editBreakpoint(i, title)) {
        _breakpoints.remove(i);
        return;
    }
    _dock->revealPanel(_breakpointsPanel);
}

void IDEDebugger::runNewDataBreakpoint()
{
    UIString suggested;
    suggestedExpression(&suggested);
    newBreakpoint(IDE_BREAK_DATA, "New data breakpoint", suggested.cStr());
}

void IDEDebugger::runNewPortBreakpoint()
{
    newBreakpoint(IDE_BREAK_PORT, "New I/O port breakpoint", "");
}

void IDEDebugger::runNewInterruptBreakpoint()
{
    newBreakpoint(IDE_BREAK_INTERRUPT, "New interrupt breakpoint", "");
}

/* A value in memory (a data breakpoint watches memory, not registers). */
bool IDEDebugger::canBreakOnChange() const
{
    IDEValueRef value;
    return _values.current(&value) && value.inMemory && !value.expression.empty();
}

/* Visual Studio's Break when value changes: a data breakpoint on the value, written. */
void IDEDebugger::runBreakOnChange()
{
    IDEValueRef value;
    _values.current(&value);
    int i = _breakpoints.add(IDE_BREAK_DATA);
    _breakpoints.edit(i).expression = value.expression;
    placeBreakpoints();
    breakpointsChanged();
    if (!_breakpoints.at(i).placed) {
        _run->say(_breakpoints.at(i).problem.cStr(), UI_ROLE_DIAG_WARNING);
    }
}

bool IDEDebugger::onBreakpoint() const
{
    return _breakpointsPanel->active() && _breakpointsPanel->atCursor() >= 0;
}

void IDEDebugger::runGoToBreakpoint()
{
    const IDEBreakpoint &b = _breakpoints.at(_breakpointsPanel->atCursor());
    if (b.kind == IDE_BREAK_LINE) {
        IDEEditorPage *page = _documents->open(b.file.cStr());
        if (page != NULL) {
            page->editor()->goTo(b.line - 1, 0);
            page->editor()->setFocus();
        }
    } else {
        _dock->revealPanel(_disassembly);
    }
}

void IDEDebugger::runEnableBreakpoint()
{
    int i = breakpointToEdit();
    _breakpoints.setEnabled(i, !_breakpoints.at(i).enabled);
    breakpointsChanged();
}

void IDEDebugger::runRemoveBreakpoint()
{
    int i = breakpointToEdit();
    _breakpoints.remove(i);
    breakpointsChanged();
    _breakpointsPanel->choose(i);
}

void IDEDebugger::enableAll(bool enabled)
{
    for (int i = 0; i < _breakpoints.count(); i++) {
        _breakpoints.setEnabled(i, enabled);
    }
    breakpointsChanged();
}

void IDEDebugger::runRemoveAllBreakpoints()
{
    _breakpoints.clear();
    breakpointsChanged();
}

/* ---- Following the edits ------------------------------------------------------------- */

/* Hears one document's text, for the breakpoints on its lines and the debugger's lines. */
class IDEDebugger::Follower : public UITextBufferListener {
public:
    Follower(IDEDebugger *d, IDEEditorPage *p) : debugger(d), page(p) {}
    virtual void textChanged(const UITextChange &change) { debugger->textEdited(page, change); }
    IDEDebugger   *debugger;
    IDEEditorPage *page;
};

/* The debugger's commands in the editor's context menu (IntelliJ's), those that can run there:
 * Add to Watches on a name, Evaluate while stopped. */
static const char *const EDITOR_COMMANDS[] = { "run.addToWatches", "run.evaluate",
                                               "run.toggleBreakpoint", "run.runToCursor" };
/* In the gutter's, on a line with a breakpoint: Visual Studio's breakpoint menu. */
static const char *const GUTTER_COMMANDS[] = { "run.editBreakpoint", "run.enableBreakpoint",
                                               "run.removeBreakpoint" };

void IDEDebugger::follow(IDEEditorPage *page)
{
    Follower *f = new Follower(this, page);
    page->editor()->addContextCommands(EDITOR_COMMANDS, (int)CORE_ARRAY_COUNT(EDITOR_COMMANDS),
                                       UICodeEditor::CONTEXT_TEXT, true);
    page->editor()->addContextCommands(GUTTER_COMMANDS, (int)CORE_ARRAY_COUNT(GUTTER_COMMANDS),
                                       UICodeEditor::CONTEXT_GUTTER, true);
    page->editor()->addTextListener(f);
    page->setValueSource(this);
    core_array_append(&_followers, &f);
}

/* `expression`'s value in the frame chosen, a tree as Watches shows it (to open its parts);
 * NULL while not stopped or when it is no expression there. */
UIWidget *IDEDebugger::valueView(const char *expression)
{
    IDEExpression e;
    IDEExprValue  v;
    UIString      why;
    if (!stopped() || _frame >= _frames.count() ||
        !e.parse(expression, &_session.symbols().variables(), &why) ||
        !e.evaluate(_frames, _frame, &v, &why)) {
        return NULL;
    }
    IDEWatchesPanel *view = new IDEWatchesPanel();
    view->setFormats(_values.formats(IDE_VIEW_TOOLTIP));
    view->setMenus(&_values, IDE_VALUE_IN_TOOLTIP);
    view->add(expression);
    view->update(_session, _frames, _frame);
    return view;
}

void IDEDebugger::unfollow(IDEEditorPage *page)
{
    for (size_t i = 0; i < _followers.count; i++) {
        Follower *f = *CORE_ARRAY_AT(&_followers, Follower *, i);
        if (f->page == page) {
            page->editor()->removeTextListener(f);
            page->setValueSource(NULL);
            delete f;
            core_array_remove(&_followers, i);
            return;
        }
    }
}

/* Lines were added or taken out of `page`: its breakpoints go with their lines, and the lines
 * of the program debugged are told where they are now. */
void IDEDebugger::textEdited(IDEEditorPage *page, const UITextChange &change)
{
    if (!page->hasPath() ||
        (change.start.line == change.oldEnd.line && change.start.line == change.newEnd.line)) {
        return;   /* no line moved */
    }
    _breakpoints.textChanged(page->path().cStr(), change);
    _edits.edited(page->path().cStr(), change);
    markEditors();
    _breakpointsPanel->update(_breakpoints, _session.description(), _session.debugging());
    saveState();
}

/* A document opened: its gutter toggles breakpoints and shows them; its edits are followed. */
void IDEDebugger::documentOpened(IDEEditorPage *page)
{
    page->editor()->setGutterListener(this);
    follow(page);
    markEditors();
}

void IDEDebugger::documentClosing(IDEEditorPage *page)
{
    unfollow(page);
}

void IDEDebugger::gutterClicked(UICodeEditor *editor, int line)
{
    int d;
    for (d = 0; d < _documents->count(); d++) {
        IDEEditorPage *page = _documents->page(d);
        if (page->editor() == editor && page->hasPath()) {
            toggleLine(page->path().cStr(), line + 1);
            breakpointsChanged();
            return;
        }
    }
}

/* ---- Kept state: breakpoints and watches --------------------------------------------- */

void IDEDebugger::readWorkspaceState(const CoreJsonValue *root, const char *dir)
{
    const CoreJsonValue *watches = root != NULL ? core_json_object_get(root, "watches") : NULL;
    _values.readFormats(root != NULL ? core_json_object_get(root, "valueFormats") : NULL);
    _breakpoints.read(root != NULL ? core_json_object_get(root, "breakpoints") : NULL, dir);
    _watches->clear();
    for (size_t i = 0; watches != NULL && watches->type == CORE_JSON_ARRAY &&
                       i < watches->as.array.count;
         i++) {
        const CoreJsonValue *w = watches->as.array.items[i];
        if (w->type == CORE_JSON_STRING) {
            _watches->add(UIString(w->as.string.ptr, w->as.string.len).cStr());
        }
    }
    placeBreakpoints();
    markEditors();
    updatePanels();
}

void IDEDebugger::writeWorkspaceState(CoreJsonWriter *w, const char *dir) const
{
    core_json_write_key(w, CORE_STR_LIT("breakpoints"));
    _breakpoints.write(w, dir);
    core_json_write_key(w, CORE_STR_LIT("watches"));
    core_json_write_begin_array(w);
    for (int i = 0; i < _watches->count(); i++) {
        core_json_write_string(w, core_str_from_cstr(_watches->watch(i).cStr()));
    }
    core_json_write_end_array(w);
    core_json_write_key(w, CORE_STR_LIT("valueFormats"));
    _values.writeFormats(w);
}

void IDEDebugger::saveState() const
{
    _builder->workspace()->saveState();
}

/* ---- The session ------------------------------------------------------------------- */

/* A register was written in the CPU panel: where the program stands may
 * have moved. */
void IDEDebugger::registersWritten()
{
    refreshFrames(true);
    updatePanels();
    markEditors();
}

void IDEDebugger::showInMemory(const RdpAddress &at)
{
    UIString text;
    ideFormatAddress(_session.description(), at, &text);
    _memory->address()->setText(text.cStr());
    _memory->update(_session);
    _dock->revealPanel(_memory);
}

/* Follow in Disassembly: the code from `at`, until the program stops again. */
void IDEDebugger::showInDisassembly(const RdpAddress &at)
{
    CoreArray placed;
    core_array_init(&placed, sizeof(RdpBreakpoint));
    _breakpoints.collect(&placed, _session.description());
    _disassembly->showAt(_session, at, (const RdpBreakpoint *)placed.data,
                         (unsigned)placed.count);
    core_array_fini(&placed);
    _dock->revealPanel(_disassembly);
}

bool IDEDebugger::hasSourceAt(const RdpAddress &at) const
{
    UIString file;
    return nowLine(lineAt(at, &file), &file) > 0;
}

/* Jump to Source: the line of `at`, its file opened there and focused. */
void IDEDebugger::goToSourceAt(const RdpAddress &at)
{
    UIString file;
    showSource(nowLine(lineAt(at, &file), &file), file);
    if (_documents->current() != NULL) {
        _documents->current()->editor()->setFocus();
    }
}

void IDEDebugger::formatsChanged()
{
    updatePanels();
    if (_evaluating != NULL) {
        _evaluating->result()->refresh();
    }
    saveState();
}

/* A value's command goes elsewhere (a panel, a source): Evaluate gives way first. */
void IDEDebugger::leaving()
{
    if (_evaluating != NULL) {
        _evaluating->end(UI_COMMAND_CANCEL);
    }
}

void IDEDebugger::updatePanels()
{
    CoreArray placed;
    core_array_init(&placed, sizeof(RdpBreakpoint));
    _breakpoints.collect(&placed, _session.description());
    refreshFrames(false);
    _cpu->update(_session);
    _disassembly->update(_session, (const RdpBreakpoint *)placed.data, (unsigned)placed.count);
    _memory->update(_session);
    _variables->update(_session, _frames, _frame);
    _watches->update(_session, _frames, _frame);
    _callStack->update(_session, _frames, _frame);
    _breakpointsPanel->update(_breakpoints, _session.description(), _session.debugging());
    core_array_fini(&placed);
}

/* The call stack of a new stop (or `again`: the registers changed); its first frame chosen. */
void IDEDebugger::refreshFrames(bool again)
{
    if (!again && _session.state() == IDE_DEBUG_STOPPED && _framesStop == _session.stops()) {
        return;
    }
    _frames.update(_session);
    _framesStop = _session.state() == IDE_DEBUG_STOPPED ? _session.stops() : 0;
    if (again ? _frame >= _frames.count() : true) {
        _frame = 0;
    }
}

/* Where the program stops at main: after its prologue, at its first line, when the program's
 * functions say where that is (as debuggers stop there); else its first instruction. */
bool IDEDebugger::mainAddress(RdpAddress *out) const
{
    const IDEVariables &v = _session.symbols().variables();
    int function = v.functionNamed("main");
    const IDESymbol *main = NULL;
    if (function >= 0) {
        *out = v.scope(function).low;
        out->offset += v.scope(function).ready;
        return true;
    }
    for (size_t i = 0; i < CORE_ARRAY_COUNT(MAIN_NAMES) && main == NULL; i++) {
        main = _session.symbols().find(MAIN_NAMES[i]);
    }
    if (main != NULL) {
        *out = main->at;
    }
    return main != NULL;
}

int IDEDebugger::stopLine(UIString *file) const
{
    UIString of;
    if (_session.state() != IDE_DEBUG_STOPPED) {
        return 0;
    }
    int line = nowLine(lineAt(_session.position(), &of), &of);
    if (file != NULL) {
        *file = of;
    }
    return line;
}

/* Where line `line` (from 1) of `file` (the program's name for it) as built is in the text
 * now: its document's edits since moved it; 0 if they took it out. */
int IDEDebugger::nowLine(int line, const UIString *file) const
{
    UIString path;
    if (line <= 0 || file == NULL) {
        return line;
    }
    path = *file;
    for (int d = 0; d < _documents->count(); d++) {   /* the editor's name for it */
        IDEEditorPage *page = _documents->page(d);
        int            f = page->hasPath() ? _session.symbols().fileOf(page->path().cStr()) : -1;
        if (f >= 0 && _session.symbols().file(f).equals(file->cStr())) {
            path = page->path();
        }
    }
    return _edits.current(path.cStr(), line - 1) + 1;
}

/* The line (from 1) and file of the code at `at`, or 0. */
int IDEDebugger::lineAt(const RdpAddress &at, UIString *file) const
{
    const IDESourceLine *l = _session.symbols().lineAt(at);
    if (l == NULL) {
        return 0;
    }
    if (file != NULL) {
        *file = _session.symbols().file(l->file);
    }
    return l->line;
}

/* The line of the frame chosen in the call stack, when it is a caller's; else 0. */
int IDEDebugger::frameLine(UIString *file) const
{
    UIString of;
    if (_session.state() != IDE_DEBUG_STOPPED || _frame <= 0 || _frame >= _frames.count()) {
        return 0;
    }
    int line = nowLine(lineAt(_frames.frame(_frame).lookup, &of), &of);
    if (file != NULL) {
        *file = of;
    }
    return line;
}

/* The breakpoints' lines, the stop's and the chosen caller's in every open document. */
void IDEDebugger::markEditors()
{
    UIString stopFile, frameFile;
    int stopAt = stopLine(&stopFile), frameAt = frameLine(&frameFile), d;
    for (d = 0; d < _documents->count(); d++) {
        IDEEditorPage *page = _documents->page(d);
        UICodeEditor::LineHighlight lines[2];
        int highlights = 0;
        CoreArray marks;
        int file = page->hasPath() ? _session.symbols().fileOf(page->path().cStr()) : -1;
        bool stopsHere = stopAt > 0 && file >= 0 &&
                         _session.symbols().file(file).equals(stopFile.cStr());
        bool frameHere = frameAt > 0 && file >= 0 &&
                         _session.symbols().file(file).equals(frameFile.cStr());
        core_array_init(&marks, sizeof(UICodeEditor::GutterMark));
        for (int i = 0; i < _breakpoints.count(); i++) {
            const IDEBreakpoint &b = _breakpoints.at(i);
            if (b.kind == IDE_BREAK_LINE && page->path().equals(b.file.cStr())) {
                UICodeEditor::GutterMark *m =
                    (UICodeEditor::GutterMark *)core_array_push(&marks);
                m->line = b.line - 1;
                /* a ring: disabled, or, while debugging, on a line without code */
                m->marks = (!b.enabled || (_session.debugging() && !b.placed)
                                ? UI_GUTTER_BREAKPOINT_UNPLACED
                                : UI_GUTTER_BREAKPOINT) |
                           (b.condition.empty() ? 0 : UI_GUTTER_CONDITIONAL) |
                           (b.suspend ? 0 : UI_GUTTER_NO_SUSPEND);
            }
        }
        if (stopsHere) {   /* the stop: its arrow, and the line in its colors */
            UICodeEditor::GutterMark *m = (UICodeEditor::GutterMark *)core_array_push(&marks);
            m->line = stopAt - 1;
            m->marks = UI_GUTTER_EXECUTION;
            lines[highlights].line = stopAt - 1;
            lines[highlights].fg = UI_ROLE_DEBUG_EXEC_FG;
            lines[highlights].bg = UI_ROLE_DEBUG_EXEC_BG;
            highlights++;
        }
        if (frameHere && !(stopsHere && frameAt == stopAt)) {   /* the caller chosen */
            lines[highlights].line = frameAt - 1;
            lines[highlights].fg = UI_ROLE_DEBUG_FRAME_FG;
            lines[highlights].bg = UI_ROLE_DEBUG_FRAME_BG;
            highlights++;
        }
        page->editor()->setGutterMarks((const UICodeEditor::GutterMark *)marks.data,
                                       (int)marks.count);
        page->editor()->setLineHighlights(lines, highlights);
        core_array_fini(&marks);
    }
}

/* Opens the file of line `line` of `file`, at that line. */
void IDEDebugger::showSource(int line, const UIString &file)
{
    PlatFileInfo info;
    IDEEditorPage *page;
    if (line == 0 || plat_file_info(file.cStr(), &info, NULL) != CORE_STATUS_OK) {
        return;
    }
    page = _documents->open(file.cStr(), false);   /* the focus stays where the user steps */
    if (page != NULL) {
        page->editor()->goTo(line - 1, 0);
    }
}

/* A frame was chosen in the Call Stack panel: its line, its variables. */
void IDEDebugger::frameChosen(int frame)
{
    UIString file;
    int line;
    if (frame < 0 || frame >= _frames.count()) {
        return;
    }
    _frame = frame;
    line = frame == 0 ? stopLine(&file) : frameLine(&file);
    showSource(line, file);
    markEditors();
    updatePanels();
}

void IDEDebugger::showStop()
{
    static const char *const WHY[] = { "", "at a breakpoint", "after the step", "paused",
                                       "ended", "the machine cannot go on", "at its start" };
    UIString where, symbol, file;
    CoreStrBuf line;
    int at = stopLine(&file);
    ideFormatAddress(_session.description(), _session.position(), &where);
    _session.symbols().describe(_session.position(), &symbol);
    core_strbuf_init(&line);
    bool temporary = _session.stopReason() == RDP_STOP_BREAK &&
                     _session.stopBreakpoint() == TEMPORARY_BREAKPOINT;
    core_strbuf_append_fmt(&line, "Stopped %s: %s%s%s%s",
                           temporary ? _temporaryWhy : WHY[_session.stopReason() % 7],
                           where.cStr(), symbol.length() ? " (" : "", symbol.cStr(),
                           symbol.length() ? ")" : "");
    if (at > 0) {
        CoreStr name = core_path_filename(core_str_from_cstr(file.cStr()));
        core_strbuf_append_fmt(&line, ", %.*s:%d", (int)name.len, name.ptr, at);
    }
    if (_session.stopReason() == RDP_STOP_BREAK) {
        int b = _breakpoints.find(_session.stopBreakpoint());
        if (b >= 0 && !_breakpoints.at(b).message.empty()) {   /* its message first */
            UIString said;
            refreshFrames(false);
            _breakpoints.at(b).log.evaluate(_frames, 0, &said);
            _run->say(said.cStr());
        }
        if (b >= 0) {   /* which one, and how many times */
            UIString what;
            IDEBreakpoints::where(_breakpoints.at(b), _session.description(), &what);
            core_strbuf_append_fmt(&line, " - breakpoint %s, hit %u", what.cStr(),
                                   _session.stopHits());
        }
        if (_session.conditionError()) {
            core_strbuf_append_cstr(&line, " (its condition could not be evaluated)");
        }
    }
    _run->say(line.data);
    core_strbuf_fini(&line);
    if (at > 0) {
        showSource(at, file);
        if (_variables->hasVariables(_session)) {
            _dock->revealPanel(_debugPanel);
        }
    } else if (_session.stopReason() != RDP_STOP_STEP) {
        _dock->revealPanel(_disassembly);
    }
}

/* A DOS extender's program is being looked for (IDEExtender): true while it is (the program
 * goes on to the next stop that may tell). */
bool IDEDebugger::extenderGoesOn(IDEDebugSession &s)
{
    UIString why;
    switch (_extender.state()) {
    case IDEExtender::STARTING:
        if (!_extender.entryCondition(s.description(), &_extenderCode)) {
            _extender.reset();
            _run->say("The emulator cannot find a DOS extender's program: no symbols",
                      UI_ROLE_DIAG_WARNING);
            return false;
        }
        /* where code becomes 32-bit at the entry's bytes, checked by the emulator; kept
         * until then, whatever stops on the way (the user's pause, steps); the breakpoints
         * that need no symbols (ports, interrupts) are there already */
        _extender.setState(IDEExtender::ENTERING);
        refreshFrames(false);
        placeBreakpoints();
        sendBreakpoints(false, s.position());
        s.go(RDP_GO_RUN);
        return true;
    case IDEExtender::ENTERING:
        if (s.stopReason() != RDP_STOP_BREAK || s.stopBreakpoint() != EXTENDER_BREAKPOINT) {
            return false;   /* the user's stop in the extender: shown as it is */
        }
        refreshFrames(true);   /* at its entry: where its objects went */
        if (!_extender.relocate(s, _frames, &why)) {
            _extender.reset();
            _run->say(why.cStr(), UI_ROLE_DIAG_WARNING);
        }
        return false;   /* now as any program: its breakpoints, main */
    default:
        return false;
    }
}

void IDEDebugger::debugStateChanged(IDEDebugSession &s)
{
    flushTraced();   /* they came before */
    if (s.state() == IDE_DEBUG_STOPPED && extenderGoesOn(s)) {
        return;
    }
    if (s.state() == IDE_DEBUG_STOPPED && _starting &&
        _extender.state() != IDEExtender::ENTERING) {   /* (once the program is found) */
        /* the first stop: the lines are known; on to the breakpoints, to main or to the
         * cursor */
        RdpAddress to;
        _starting = false;
        refreshFrames(false);   /* data breakpoints are placed where the program stands */
        placeBreakpoints();
        bool toCursor = _startGoal == START_CURSOR && cursorAddress(&to);
        if ((toCursor || (_startGoal != START_FREE && mainAddress(&to))) &&
            !s.symbols().isAt(to, s.position())) {   /* (there already: a stop there) */
            _temporaryWhy = toCursor ? "at the cursor" : "at main";
            sendBreakpoints(true, to);
            s.go(RDP_GO_RUN);
            return;
        }
        sendBreakpoints(false, s.position());
        if (_startGoal == START_FREE) {
            s.go(RDP_GO_RUN);
            return;
        }
    }
    if (s.state() == IDE_DEBUG_STOPPED && _temporary) {
        /* the temporary stop was only for that run, wherever it stopped */
        sendBreakpoints(false, s.position());
    }
    if (s.state() == IDE_DEBUG_STOPPED && lineStepGoesOn()) {
        return;   /* the step by lines is not over */
    }
    switch (s.state()) {
    case IDE_DEBUG_STOPPED:
        readHits();
        showStop();
        break;
    case IDE_DEBUG_ENDED: {
        CoreStrBuf line;
        core_strbuf_init(&line);
        core_strbuf_append_fmt(&line, "The program ended with exit code %d", s.exitCode());
        _run->say(line.data);
        core_strbuf_fini(&line);
        _lineStep = false;
        break;
    }
    default:
        break;
    }
    markEditors();
    updatePanels();
    /* IntelliJ's: Run's icon Rerun's while the program runs */
    _commands->setIcon("run.run", _session.active() && !stopped() ? UI_ICON_RERUN : UI_ICON_RUN);
    if (_rerun != AFTER_NOTHING && s.state() == IDE_DEBUG_ENDED) {
        app_loop_post(s.loop(), startAgain, this);   /* once its emulator is gone too */
    }
}

void IDEDebugger::startAgain(void *user)
{
    IDEDebugger *d = (IDEDebugger *)user;
    After        again = d->_rerun;
    if (again != AFTER_NOTHING && !d->_session.active()) {
        d->_rerun = AFTER_NOTHING;
        d->start(again == AFTER_DEBUG);
    }
}

static uint32_t u32At(const uint8_t *p)
{
    return (uint32_t)(p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24);
}

/* Tracepoints met: their messages, said together once the events that came are taken. */
void IDEDebugger::debugTrace(IDEDebugSession &s, const uint8_t *records, size_t size)
{
    size_t at = 0;
    while (at + 12 <= size) {
        uint32_t n = u32At(records + at);
        int      i = _breakpoints.find(u32At(records + at + 4));
        if (n < 8 || at + 4 + n > size) {
            break;
        }
        if (i >= 0 && !_breakpoints.at(i).suspend) {
            _breakpoints.edit(i).hits = u32At(records + at + 8);
            if (!_breakpoints.at(i).message.empty()) {
                UIString text;
                _breakpoints.at(i).log.show(_frames, records + at + 12, n - 8, &text);
                _traced.add(text.cStr());
            }
        }
        at += 4 + (size_t)n;
    }
    if (_traced.count() > 0 && !_tracedPosted) {
        _tracedPosted = true;
        app_loop_post(s.loop(), sayTraced, this);
    }
}

void IDEDebugger::sayTraced(void *user)
{
    IDEDebugger *d = (IDEDebugger *)user;
    d->_tracedPosted = false;
    d->flushTraced();
}

/* The tracepoints' messages not said yet, before what follows them. */
void IDEDebugger::flushTraced()
{
    if (_traced.count() > 0) {
        _run->say(_traced);
        _traced.clear();
    }
}

void IDEDebugger::debugMessage(IDEDebugSession &session, const char *text)
{
    CORE_UNUSED(session);
    _run->say(text, UI_ROLE_DIAG_ERROR);
}
