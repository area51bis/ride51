#include "ide/build/IDEBuilder.h"

#include "core/path.h"
#include "ide/tools/IDEPlatformsDialog.h"
#include "plat/fs.h"
#include "ui/widgets/UIMessageBox.h"

#include <stdio.h>

/* Every command: id, label, shortcut, action and when it can run. */
struct IDEBuilder::Command {
    const char *id;
    const char *label;
    PlatKey     key;
    uint32_t    modifiers;
    void (IDEBuilder::*run)();
    bool (IDEBuilder::*enabled)() const;
};

#define F_KEY(n) PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_F##n)

const IDEBuilder::Command IDEBuilder::COMMANDS[] = {
    { "build.build", "&Build", F_KEY(9), PLAT_MOD_CTRL, &IDEBuilder::runBuild,
      &IDEBuilder::canBuild },
    { "build.rebuild", "&Rebuild", PLAT_KEY_NONE, 0, &IDEBuilder::runRebuild,
      &IDEBuilder::canBuild },
    { "build.clean", "C&lean", PLAT_KEY_NONE, 0, &IDEBuilder::runClean, &IDEBuilder::canBuild },
    /* Visual Studio's Batch Build, of the active configuration */
    { "build.buildAllTargets", "Build all &targets", PLAT_KEY_NONE, 0,
      &IDEBuilder::runBuildAllTargets, &IDEBuilder::canBuildAllTargets },
    { "build.cancel", "&Cancel build", PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_PAUSE), PLAT_MOD_CTRL,
      &IDEBuilder::runCancel,
      &IDEBuilder::isRunning },
    { "build.nextProblem", "&Next problem", F_KEY(8), PLAT_MOD_ALT, &IDEBuilder::runNext,
      &IDEBuilder::hasDiagnostics },
    { "build.previousProblem", "&Previous problem", F_KEY(7), PLAT_MOD_ALT,
      &IDEBuilder::runPrevious, &IDEBuilder::hasDiagnostics },
};

IDEBuilder::IDEBuilder(IDEDocuments *documents, IDEWorkspace *workspace, UIDockArea *dock,
                       UICommandTable &commands, AppLoop *loop, IDETools &tools)
    : _documents(documents), _workspace(workspace), _dock(dock), _tools(tools), _loop(loop),
      _build(loop, tools), _output(new IDEOutputPanel(this)),
      _problems(new IDEProblemsPanel(this)), _current(-1), _follower(NULL), _batch(-1)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        commands.add(COMMANDS[i].id, COMMANDS[i].label,
                     UIShortcut(COMMANDS[i].key, COMMANDS[i].modifiers), this);
    }
    commands.setIcon("build.build", UI_ICON_BUILD);
    commands.setIcon("build.cancel", UI_ICON_STOP);
    _output->setShortcut(UIShortcut('4', PLAT_MOD_ALT));
    _problems->setShortcut(UIShortcut('6', PLAT_MOD_ALT));
    _dock->addPanel(_output);
    _dock->addPanel(_problems);
    _documents->headers().setProvider(this);
    _documents->addListener(this);
    _workspace->addListener(this);
    documentShown(_documents->current());
}

IDEBuilder::~IDEBuilder()
{
    _workspace->removeListener(this);
    _documents->removeListener(this);
    _documents->headers().setProvider(NULL);
}

/* Without a project, the current document is what Build builds: its platform is the context's. */
void IDEBuilder::documentShown(IDEEditorPage *page)
{
    _workspace->setLooseFile(page ? page->path().cStr() : "");
}

void IDEBuilder::workspaceChanged(IDEWorkspace &workspace, unsigned what)
{
    int i;
    CORE_UNUSED(workspace);
    if (!(what & (IDE_WORKSPACE_ACTIVE | IDE_WORKSPACE_CONTENTS))) {
        return;
    }
    for (i = 0; i < _documents->count(); i++) {
        _documents->page(i)->analyzeNow();
        _documents->page(i)->annotateNow();
    }
}

void IDEBuilder::includeDirs(const char *file, UIStringList *out)
{
    IDEResolvedConfig       config;
    const IDEProject       *project = _workspace->project();
    const IDEToolchain     *toolchain;
    const IDEToolchainStep *step;
    const IDEToolInfo      *tool;
    IDEToolLocation         location;
    UIStringList            own;
    int                     i;

    _workspace->resolveFor(file, &config);
    config.list("build.includeDirs", &own);
    for (i = 0; i < own.count(); i++) {
        /* relative to the project's directory, or to the loose file's */
        CoreStr    dir = core_path_parent(core_str_from_cstr(file));
        CoreStrBuf path;
        core_strbuf_init(&path);
        if (project) {
            UIString full;
            project->absolute(own.at(i).cStr(), &full);
            core_strbuf_append_cstr(&path, full.cStr());
        } else {
            if (!core_path_is_absolute(core_str_from_cstr(own.at(i).cStr()))) {
                core_strbuf_append_str(&path, dir);
            }
            core_path_append(&path, core_str_from_cstr(own.at(i).cStr()));
            core_path_normalize(&path);
        }
        out->add(core_strbuf_cstr(&path));
        core_strbuf_fini(&path);
    }
    toolchain = IDEToolchains::find(config.platform(), config.string("toolchain"));
    if (!toolchain) {
        return;
    }
    step = IDEToolchains::compileStep(*toolchain, file, config.string("assembler"), &config);
    tool = IDETools::find((step ? step : &toolchain->steps[0])->tool);
    if (tool && _tools.locate(*tool, &location, NULL)) {
        IDEBuildPlan::includeDirs(*toolchain, location, out);
    }
    /* the libraries its options use (Allegro): their headers, in include/ */
    for (const IDEToolchainOption *row = step ? step->options : NULL; row && row->setting;
         row++) {
        const IDEToolInfo *library = IDEToolchains::libraryOf(*row);
        CoreStrBuf         dir;
        if (library == NULL || !IDEToolchains::applies(*row, config) ||
            !_tools.locate(*library, &location, NULL)) {
            continue;
        }
        core_strbuf_init(&dir);
        core_strbuf_append_cstr(&dir, location.root.cStr());
        core_path_append(&dir, CORE_STR_LIT("include"));
        if (out->find(core_strbuf_cstr(&dir)) < 0) {
            out->add(core_strbuf_cstr(&dir));
        }
        core_strbuf_fini(&dir);
    }
}

/* The step of `plan` (made for `file`) that compiles `file`, or the program's; -1: none. */
static int compileStepOf(const IDEBuildPlan &plan, const char *file)
{
    for (int i = 0; i < plan.count(); i++) {
        if (plan.at(i).source.equals(file)) {
            return i;
        }
    }
    for (int i = 0; i < plan.count(); i++) {
        if (plan.at(i).step->kind == IDE_STEP_PROGRAM) {
            return i;
        }
    }
    return -1;
}

void IDEBuilder::compileArguments(const char *file, UIStringList *out)
{
    IDEBuildRequest request;
    IDEBuildPlan    plan;
    int             step;

    this->request(file, &request);
    plan.make(request, _tools);
    step = compileStepOf(plan, file);
    for (int i = 0; step >= 0 && i < plan.at(step).arguments.count(); i++) {
        out->add(plan.at(step).arguments.at(i).cStr());
    }
}

void IDEBuilder::compileTool(const char *file, UIString *out)
{
    IDEBuildRequest request;
    IDEBuildPlan    plan;
    int             step;

    this->request(file, &request);
    plan.make(request, _tools);
    step = compileStepOf(plan, file);
    out->set(step >= 0 ? plan.at(step).step->tool : "");
}

/* The sources the plan that builds `file` compiles. */
void IDEBuilder::sources(const char *file, UIStringList *out)
{
    IDEBuildRequest request;
    IDEBuildPlan    plan;
    this->request(file, &request);
    plan.make(request, _tools);
    for (int i = 0; i < plan.count(); i++) {
        if (plan.at(i).step->kind == IDE_STEP_COMPILE) {
            out->add(plan.at(i).source.cStr());
        }
    }
}

const IDEBuilder::Command *IDEBuilder::find(UICommandId id)
{
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(COMMANDS); i++) {
        if (id == COMMANDS[i].id) {
            return &COMMANDS[i];
        }
    }
    return NULL;
}

bool IDEBuilder::commandEnabled(UICommandId id)
{
    const Command *c = find(id);
    return c && (this->*c->enabled)();
}

void IDEBuilder::commandExecute(UICommandId id)
{
    const Command *c = find(id);
    if (c && (this->*c->enabled)()) {
        (this->*c->run)();
    }
}

/* ---- Building ------------------------------------------------------------ */

/* Every document with changes that has a file saved; a loose file's
 * document even when new (asking where). False if the user cancelled. */
bool IDEBuilder::saveForBuild()
{
    IDEEditorPage *loose = _workspace->project() ? NULL : _documents->current();
    int            i;

    if (loose && (loose->isModified() || !loose->hasPath()) && !_documents->save(loose)) {
        return false;
    }
    for (i = 0; i < _documents->count(); i++) {
        IDEEditorPage *page = _documents->page(i);
        if (page != loose && page->hasPath() && page->isModified()) {
            _documents->save(page);
        }
    }
    return true;
}

void IDEBuilder::request(const char *loose, IDEBuildRequest *out) const
{
    if (_workspace->project()) {
        targetRequest(_workspace->active(IDE_LIST_TARGET), out);
    } else {
        const char *platform = _workspace->platformOf(loose);
        out->forFile(loose, platform, _workspace->globals(platform));
    }
}

void IDEBuilder::targetRequest(int target, IDEBuildRequest *out) const
{
    const IDEProject *project = _workspace->project();
    out->forProject(*project, _workspace->active(IDE_LIST_CONFIG), target,
                    _workspace->globals(project->targetPlatform(target)));
}

/* A line of the builder's own in the output. */
void IDEBuilder::say(const char *text, IDESeverity severity)
{
    _output->view()->addLine(core_str_from_cstr(text), severity, -1);
}

IDEBuildFollower::~IDEBuildFollower() {}

/* The Output panel emptied and shown, for a build or a clean. */
void IDEBuilder::startOutput()
{
    _output->view()->clear();
    _problems->clear();
    _current = -1;
    _dock->revealPanel(_output);
    if (!_tools.loadProblem().empty()) {
        say(_tools.loadProblem().cStr(), IDE_SEVERITY_WARNING);
    }
}

void IDEBuilder::activeRequest(IDEBuildRequest *out) const
{
    /* a project builds without a document open; a loose file is the current document */
    request(_documents->current() ? _documents->current()->path().cStr() : "", out);
}

/* Removes what building `request` writes: the objects' directory (a project's whole build
 * directory of its configuration) and every output of its plan; says what it did. */
void IDEBuilder::clean(const IDEBuildRequest &request)
{
    IDEBuildPlan plan;
    UIStringList files;
    PlatFileInfo info;
    CoreError    err;
    const char  *tree = request.loose ? request.objects.cStr() : request.build.cStr();
    char         line[512];
    int          removed = 0, i;

    if (!core_path_is_absolute(core_str_from_cstr(request.dir.cStr()))) {
        say("Clean: nothing to remove (the file is not saved)", IDE_SEVERITY_NONE);
        return;   /* a new document: nothing was built, and no directory to clean */
    }
    plan.make(request, _tools);   /* what it cannot plan (a tool missing) it does not write */
    plan.outputs(&files);
    if (!request.dist.empty() && !plan.program().empty()) {
        UIString copy;
        IDEBuild::distProgram(request.dist, plan.program(), &copy);
        files.add(copy.cStr());
    }
    snprintf(line, sizeof line, "Cleaning %s", request.label.cStr());
    say(line, IDE_SEVERITY_NONE);
    for (i = 0; i < files.count(); i++) {
        if (plat_file_info(files.at(i).cStr(), &info, NULL) != CORE_STATUS_OK || info.is_dir) {
            continue;
        }
        if (plat_file_remove(files.at(i).cStr(), &err) == CORE_STATUS_OK) {
            removed++;
        } else {
            say(err.message, IDE_SEVERITY_ERROR);
        }
    }
    if (plat_file_info(tree, &info, NULL) == CORE_STATUS_OK && info.is_dir) {
        if (plat_dir_remove_tree(tree, &err) == CORE_STATUS_OK) {
            removed++;
        } else {
            say(err.message, IDE_SEVERITY_ERROR);
        }
    }
    snprintf(line, sizeof line, removed > 0 ? "Clean: %d removed" : "Clean: nothing to remove",
             removed);
    say(line, IDE_SEVERITY_NONE);
}

void IDEBuilder::runClean()
{
    IDEBuildRequest request;
    if (!canBuild()) {
        return;
    }
    startOutput();
    activeRequest(&request);
    clean(request);
}

bool IDEBuilder::buildActive(IDEBuildFollower *then, bool cleanFirst)
{
    IDEBuildRequest request;

    if (!canBuild() || !saveForBuild()) {
        return false;
    }
    startOutput();
    activeRequest(&request);
    if (cleanFirst) {
        clean(request);
    }
    {
        /* a tool the build needs that is nowhere: offered first */
        IDEBuildPlan trial;
        if (!trial.make(request, _tools) && trial.missingTool() &&
            !_tools.configuredPath(trial.missingTool()->id)[0]) {
            offerTool(*trial.missingTool());   /* the build tells what is still missing */
        }
    }
    _follower = then;
    if (!_build.start(request, this)) {
        _follower = NULL;
        return false;
    }
    return true;
}

bool IDEBuilder::canBuildAllTargets() const
{
    return _workspace->project() && !_build.running();
}

/* Each target in the active configuration, in their order, stopping at the first that
 * fails; the output and the diagnostics of all of them together. */
void IDEBuilder::runBuildAllTargets()
{
    IDEBuildRequest request;
    if (!canBuildAllTargets() || !saveForBuild()) {
        return;
    }
    startOutput();
    _batch = 0;
    targetRequest(0, &request);
    if (!_build.start(request, this)) {
        _batch = -1;
    }
}

bool IDEBuilder::offerTool(const IDEToolInfo &tool)
{
    char            text[512];
    IDEToolLocation location;
    snprintf(text, sizeof text,
             "%s, which builds this %s, is not installed. Install it from Platforms and "
             "tools?",
             tool.name, _workspace->project() ? "project" : "file");
    if (UIMessageBox::show(_dock, "Build", text, UI_MESSAGE_YES_NO) != UI_COMMAND_YES) {
        return false;
    }
    {
        IDEPlatformsDialog dialog(&_tools, _loop);
        dialog.select(tool);
        dialog.exec(_dock);
    }
    return _tools.locate(tool, &location, NULL);
}

void IDEBuilder::buildLine(IDEBuild &build, int index, CoreStr text, IDESeverity severity,
                           int diagnostic)
{
    CORE_UNUSED(build);
    CORE_UNUSED(index);
    _output->view()->addLine(text, severity, diagnostic);
}

void IDEBuilder::buildFinished(IDEBuild &build)
{
    IDEBuildFollower *follower;
    if (_batch >= 0 && build.state() == IDE_BUILD_SUCCEEDED &&
        _batch + 1 < _workspace->project()->count(IDE_LIST_TARGET)) {
        IDEBuildRequest request;
        targetRequest(++_batch, &request);
        _build.start(request, this, true);
        return;
    }
    _batch = -1;
    follower = _follower;
    _follower = NULL;
    _problems->setDiagnostics(build.diagnostics());
    if (build.diagnostics().count() > 0) {
        _dock->revealPanel(_problems);
    }
    if (follower != NULL) {
        follower->buildEnded(build);
    }
}

/* ---- Going to diagnostics ------------------------------------------------ */

void IDEBuilder::showDiagnostic(int index)
{
    const IDEDiagnostic *d;
    IDEEditorPage       *page;

    if (index < 0 || index >= _build.diagnostics().count()) {
        return;
    }
    d = &_build.diagnostics().at(index);
    _current = index;
    _problems->select(index);
    _output->view()->showLine(d->outputLine);
    if (d->file.empty()) {
        _dock->showPanel(_output);
        return;
    }
    _documents->aboutToJump();
    page = _documents->open(d->file.cStr());
    if (page) {
        page->editor()->goTo(d->line - 1, d->column > 0 ? d->column - 1 : 0);
        page->editor()->setFocus();
    }
}

void IDEBuilder::runNext()
{
    showDiagnostic((_current + 1) % _build.diagnostics().count());
}

void IDEBuilder::runPrevious()
{
    int n = _build.diagnostics().count();
    showDiagnostic(_current < 0 ? n - 1 : (_current + n - 1) % n);
}
