/*
 * ide/build/IDEBuilder.h - Building from the IDE (spec §6.6, D-042, D-044):
 * the Build commands, the Output and Problems panels, and going from a
 * diagnostic to its place in the code.
 *
 * Build (build.build, F9) builds the open project in its active build
 * configuration and target (D-055); without a project nothing builds
 * (D-104: a file alone is only edited, as in CLion and Visual Studio). It
 * saves every document with changes that has a file first, since the
 * build may read them. The Output panel shows what the
 * build prints as it comes, without taking the focus from the editor; at
 * the end the Problems panel shows the diagnostics, if there are any.
 *
 * A project not trusted (D-114) builds nothing: Build, and Run and Debug
 * through it, ask first whether to trust it (IntelliJ's safe mode); Cancel
 * builds nothing. Only a trusted project's files run their external
 * commands as they are analysed (commandsRefused). The editor reads Z51's
 * resources' module (`import "res"`, D-143) as the build of the active
 * target will write it (madeFiles), built or not; the documents are
 * analysed again when the project, its files or the active target change.
 *
 * Build all targets (build.buildAllTargets, Visual Studio's Batch Build)
 * builds the project's targets one after the other in the active build
 * configuration, stopping at the first that fails; their output and
 * diagnostics together (D-093).
 * Rebuild (build.rebuild) cleans first, then builds; Clean (build.clean)
 * removes what a build of the same thing writes: the project's
 * build/<target>/<configuration> and every output of its plan (the
 * program, symbols, lines), saying how many in the Output panel (Visual
 * Studio's Clean and Rebuild).
 * Cancel build (build.cancel, Ctrl+F2) kills the tool. Next and Previous
 * problem (build.nextProblem, Alt+F8; build.previousProblem, Alt+F7, as
 * in Borland C++) go through the diagnostics of the last build, wrapping
 * around. Going to a diagnostic (also Enter or a double-click in either
 * panel) selects it in both panels and opens its file at its line, with
 * the focus in the editor; a diagnostic without a file shows its line of
 * the output. When the tool a build needs is nowhere (and no path of the
 * user's is configured for it), Build first offers to install it: the
 * Platforms and tools dialog opens on it (D-054), and the build goes on
 * either way (failing as before when the tool is still missing).
 *
 * Limits: the editor does not mark the lines of
 * diagnostics yet, and they do not move with later edits; a compiler's
 * column is taken as a character column.
 * It also tells the documents' analysis where the headers are: the
 * include directories of the context's settings, then those of the
 * toolchain that would build the file (D-046), and the arguments the
 * build gives it (a file without a project as if it were built alone,
 * for the platform its type belongs to: IDEWorkspace); when the active
 * configuration or target or the settings change, the open documents are
 * analysed again.
 *
 * Ownership: owns its build; the dock area owns the panels. Thread-safety:
 * UI thread only.
 */
#ifndef IDE_BUILD_BUILDER_H
#define IDE_BUILD_BUILDER_H

#include "ide/build/IDEBuild.h"
#include "ide/build/IDEOutputPanel.h"
#include "ide/build/IDEProblemsPanel.h"
#include "ide/build/IDEResourcePreview.h"
#include "ide/build/IDEToolIncludes.h"
#include "ide/editor/IDEDocuments.h"
#include "ide/workspace/IDEWorkspace.h"
#include "ui/dock/UIDockArea.h"

/* Hears the end of a build it asked for (Run and Debug build first). */
class IDEBuildFollower {
public:
    virtual ~IDEBuildFollower();
    virtual void buildEnded(const IDEBuild &build) = 0;
};

class IDEBuilder : public UICommandHandler,
                   public IDEBuildContext,
                   public IDEResourcePreviewer,
                   private IDEDocumentsListener,
                   private IDEWorkspaceListener,
                   private IDEBuildListener,
                   private IDEDiagnosticNavigator {
public:
    /* Adds its commands to `commands` and its panels to `dock`. */
    IDEBuilder(IDEDocuments *documents, IDEWorkspace *workspace, UIDockArea *dock,
               UICommandTable &commands, AppLoop *loop, IDETools &tools);
    virtual ~IDEBuilder();

    const IDEBuild   &build() const { return _build; }
    IDEOutputPanel   *output() const { return _output; }
    IDEProblemsPanel *problems() const { return _problems; }
    const char       *platform() const { return _workspace->platform(); }
    IDEWorkspace     *workspace() const { return _workspace; }
    const IDETools   &tools() const { return _tools; }
    /* The diagnostic last gone to, or -1. */
    int               currentDiagnostic() const { return _current; }

    /* Builds the open project (see above); `then` hears when the build ends. False when no
     * build started (no project, a build running): `then` hears nothing. */
    bool buildActive(IDEBuildFollower *then = NULL, bool cleanFirst = false);
    /* Goes to diagnostic `index` of the last build. */
    virtual void showDiagnostic(int index);

    /* UICommandHandler */
    virtual bool commandEnabled(UICommandId id);
    virtual void commandExecute(UICommandId id);

    /* IDEBuildContext: the include directories of the toolchain that
     * would build `file` (the platform's first one for a header); the
     * arguments of the step of the build plan that compiles it (the
     * program's step when none names it: Z51's whole program). */
    virtual void includeDirs(const char *file, UIStringList *out);
    virtual void compileArguments(const char *file, UIStringList *out);
    virtual void compileTool(const char *file, UIString *out);
    virtual void compilePlatform(const char *file, UIString *out);
    virtual void assemblyLanguage(const char *file, UIString *out);
    virtual void sources(const char *file, UIStringList *out);
    virtual void buildDir(const char *file, UIString *out);
    virtual void commandTools(const char *file, UIString *out);
    virtual const char *commandsRefused(const char *file);
    virtual void madeFiles(const char *file, UIStringList *paths, UIStringList *texts);

    /* IDEResourcePreviewer: imgconv with the target's z51c machine and defines */
    virtual bool previewResource(const IDEProject &project, int target, const char *file,
                                 UITooltipImage *image, UIStringList *told);

protected:
    /* The open project is not trusted (D-114): asks whether to trust it ("Trust project?");
     * true to trust it. Virtual so tests answer. */
    virtual bool askTrust();
    /* `tool`, which a build needs, is nowhere: asks whether to install it
     * and opens Platforms and tools on it. True if it is there afterwards.
     * Virtual so tests answer. */
    virtual bool offerTool(const IDEToolInfo &tool);

private:
    struct Command;
    static const Command COMMANDS[];

    IDEDocuments     *_documents;
    IDEWorkspace     *_workspace;
    UIDockArea       *_dock;
    IDETools         &_tools;
    AppLoop          *_loop;
    IDEBuild          _build;
    IDEToolIncludes   _toolIncludes;   /* its compilers' own header directories */
    IDEOutputPanel   *_output;
    IDEProblemsPanel *_problems;
    int               _current;
    IDEBuildFollower *_follower;
    int               _batch;   /* the target Build all targets builds, or -1 */

    static const Command *find(UICommandId id);
    void saveForBuild();
    /* What the analysis of `file` takes as its build: the open project's active target, or
     * `file` alone (IDEWorkspace::platformOf). */
    void request(const char *file, IDEBuildRequest *out) const;
    /* The open project's target `target` in the active build configuration. */
    void targetRequest(int target, IDEBuildRequest *out) const;
    void say(const char *text, IDESeverity severity);
    void startOutput();
    void clean(const IDEBuildRequest &request);

    virtual void buildLine(IDEBuild &build, int index, CoreStr text, IDESeverity severity,
                           int diagnostic);
    virtual void buildFinished(IDEBuild &build);
    /* IDEDocumentsListener: without a project, the context's platform is the current
     * document's. */
    virtual void documentShown(IDEEditorPage *page);
    /* IDEWorkspaceListener: another configuration or target, or settings changed: the
     * documents analysed again with the build's arguments (#if ZX, #if CPC). */
    virtual void workspaceChanged(IDEWorkspace &workspace, unsigned what);

    /* Command actions and conditions. */
    void runBuild() { buildActive(); }
    void runRebuild() { buildActive(NULL, true); }
    void runClean();
    void runBuildAllTargets();
    bool canBuildAllTargets() const;
    void runCancel() { _build.cancel(); }
    void runNext();
    void runPrevious();
    bool canBuild() const { return _workspace->project() && !_build.running(); }
    void readToolIncludes(const char *file, const IDEToolchainStep *as, bool header,
                          UIStringList *out);
    /* Whether the open project is trusted, asking first when it is not (askTrust). */
    bool trusted();
    bool isRunning() const { return _build.running(); }
    bool hasDiagnostics() const { return _build.diagnostics().count() > 0; }

    IDEBuilder(const IDEBuilder &);
    IDEBuilder &operator=(const IDEBuilder &);
};

#endif /* IDE_BUILD_BUILDER_H */
