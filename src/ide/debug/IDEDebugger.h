/*
 * ide/debug/IDEDebugger.h - Running and debugging from the IDE (spec
 * §6.7, D-048 step 5, D-050): the Run menu's commands and the debugger's
 * panels.
 *
 * Run (run.run, Ctrl+F9) builds the current document and runs the program
 * in its platform's emulator, in the emulator's window; while debugging
 * and stopped, it goes on. Debug (run.debug, Shift+F9) builds and runs it
 * for the debugger, which stops it at main: at its first line after its
 * prologue when the program's functions are known (as debuggers stop
 * there), else at the symbol "main_", "_main" or "main"; at its first
 * instruction when there is none. Step into
 * (F7) and Step over (F8) also start debugging when nothing runs; Step
 * out (Shift+F8) runs until the routine returns. Run to cursor (F4,
 * Borland's Go to cursor) runs to the editor's line or the Disassembly's
 * instruction (from the start, instead of main, when nothing runs) with a
 * temporary breakpoint that any stop takes away. Pause stops a running
 * program; Stop (Ctrl+F2, Borland's Program reset) ends it and the
 * emulator. Toggle breakpoint (Ctrl+F8) sets or clears one on the
 * Disassembly panel's line with the cursor; breakpoints stay for the
 * next sessions. A click on an editor's gutter, left of the line numbers,
 * sets or clears one on that line; the gutter shows them (a dot; a ring
 * while debugging when no code is there) and the line where the program
 * stopped (an arrow, and the line in the execution colors).
 *
 * Source lines (the toolchain's line information, IDESymbols): when the
 * program stops on a line, its file opens at it and the line shows in the
 * debugging color; Step into and Step over then go by lines (the
 * emulator runs a line's address ranges, over or into its calls), and a
 * step into code without lines (the C library) comes back out and goes on
 * to the end of the line, as Borland's debugger does; a step into a
 * function goes on through its prologue to its first line. With the focus in
 * the Disassembly panel they go by instructions. Toggle breakpoint sets
 * one on the editor's line (placed on the first line with code from it
 * when the program's lines are known) or, in the Disassembly panel, on an
 * instruction; breakpoints show in the editor too.
 *
 * When the program stops, the call stack is unwound (IDEFrames) and the
 * Disassembly panel shows where, the CPU and Memory panels what it has,
 * the Call Stack panel its frames (Enter there chooses one: its line in
 * the editor, in the frame colors, and its variables), the Variables
 * panel the variables of the frame chosen (with the
 * program's types and variables: z51's, Open Watcom's DWARF), and the Run
 * panel what happened; a stop on a line of a program with variables
 * shows Variables.
 *
 * What runs is what Build built (IDEBuilder: the open project; without
 * one nothing runs, D-104), from the project's dist directory (D-053).
 * Its command line (Run ▸ Arguments) is the active run configuration's
 * `run.arguments`, which the dialog sets there and saves in ride51.json.
 *
 * Breakpoints (IDEBreakpoints) and watches are kept with the user's state
 * (IDEWorkspaceState): a project's in its .ride51/workspace.json, the loose
 * sources' in the IDE's loose state file (IDEWorkspace::setLooseStateFile).
 * Editing a source moves its breakpoints with their lines, and the program's
 * lines (of the text that was built) are shown where they are now
 * (IDESourceEdits); a breakpoint
 * set on a line while debugging goes to the code that line was built from.
 * The Breakpoints panel lists them (Enter, Space, Delete).
 *
 * Expressions (IDEExpression): Add watch (Ctrl+F7), Evaluate/Modify, Set
 * value (F2 in Variables and Watches). A value's context menu (Variables,
 * Watches, Evaluate's result, the editor's tooltip, the CPU panel's
 * registers) has the commands on it (IDEValueCommands: View as, Follow in
 * Memory...); each view's formats are kept with the watches.
 *
 * The program's screen is the Screen panel's (IDEScreenPanel; the
 * setting run.screen, D-051), shown when it starts (and focused when it
 * only runs, for its keys); Capture keyboard and mouse (Ctrl+Alt+G,
 * QEMU's) gives it every key and the mouse, Ctrl+Alt+G again or Right
 * Ctrl (VirtualBox's host key) releases them.
 * Ownership: owns its session; the dock area owns the panels.
 * Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_DEBUGGER_H
#define IDE_DEBUG_DEBUGGER_H

#include "ide/build/IDEBuilder.h"
#include "ide/debug/IDEBreakpointDialog.h"
#include "ide/debug/IDEBreakpoints.h"
#include "ide/debug/IDEBreakpointsPanel.h"
#include "ide/debug/IDECallStackPanel.h"
#include "ide/debug/IDEDebugPanel.h"
#include "ide/debug/IDECpuPanel.h"
#include "ide/debug/IDEDebugPanels.h"
#include "ide/debug/IDEDebugSession.h"
#include "ide/debug/IDEExtender.h"
#include "ide/debug/IDEFrames.h"
#include "ide/debug/IDEScreenPanel.h"
#include "ide/debug/IDEValueCommands.h"
#include "ide/debug/IDEVariablesPanel.h"
#include "ide/debug/IDEWatchesPanel.h"
#include "ui/widgets/UICommandStrip.h"

class IDEEvaluateDialog;
class UIApplication;

class IDEDebugger : public UICommandHandler,
                    private IDEDocumentsListener,
                    private UICodeEditor::GutterListener,
                    private IDEDebugListener,
                    private IDECpuPanel::Listener,
                    private IDECallStackPanel::Listener,
                    private IDEScreenPanel::Listener,
                    private IDEBuildFollower,
                    private IDEValueSource,
                    private IDEValueCommands::Host,
                    private UITreeView::RowEditor,
                    public UICommandChooser,
                    public IDEWorkspaceState {
public:
    /* The Run menu of its commands (owned by the caller). */
    UIMenu *createMenu(const char *title) const;

    /* Adds its commands to `commands` and its panels to `dock`. */
    IDEDebugger(IDEDocuments *documents, IDEBuilder *builder, UIDockArea *dock,
                UICommandTable &commands, AppLoop *loop);
    virtual ~IDEDebugger();

    IDEDebugSession     &session() { return _session; }
    IDECpuPanel         *cpu() const { return _cpu; }
    IDEDisassemblyPanel *disassembly() const { return _disassembly; }
    IDEMemoryPanel      *memory() const { return _memory; }
    IDEDebugPanel       *debugPanel() const { return _debugPanel; }
    IDEVariablesPanel   *variables() const { return _variables; }
    IDECallStackPanel   *callStack() const { return _callStack; }
    IDEWatchesPanel     *watches() const { return _watches; }
    IDEBreakpointsPanel *breakpointsPanel() const { return _breakpointsPanel; }
    const IDEFrames     &frames() const { return _frames; }
    int                  chosenFrame() const { return _frame; }
    IDERunPanel         *runPanel() const { return _run; }
    IDEScreenPanel      *screen() const { return _screen; }
    /* How many programs it has started (Run, Debug, a restart). */
    unsigned             startCount() const { return _starts; }
    /* The application whose input the Screen panel captures (run.captureInput; NULL: none). */
    void                 setApplication(UIApplication *app) { _application = app; }
    unsigned             breakpointCount() const { return (unsigned)_breakpoints.count(); }
    const IDEBreakpoints &breakpoints() const { return _breakpoints; }
    /* The line where the program stopped (from 1) and its file, or 0. */
    int                  stopLine(UIString *file) const;
    /* The command line of what Run starts now: the project's active run configuration's
     * (Run ▸ Arguments). */
    void                 programArguments(UIString *out) const;

    /* IDEWorkspaceState: the breakpoints and watches (a project's, or the loose sources'). */
    virtual void readWorkspaceState(const CoreJsonValue *root, const char *dir);
    virtual void writeWorkspaceState(CoreJsonWriter *w, const char *dir) const;

    /* The program's registers or memory were changed: every panel reads them again. */
    void                 valuesChanged();
    /* The commands on a value, and how values show. */
    IDEValueCommands    &values() { return _values; }

    /* UICommandHandler */
    virtual bool commandEnabled(UICommandId id);
    /* The tool bar's: Resume program in Debug's place while stopped (F9 also starts). */
    virtual bool commandReplaces(UICommandId id) const;
    virtual void commandExecute(UICommandId id);

private:
    struct Command;
    static const Command COMMANDS[];
    enum { MAX_HITS = 4096 };

    enum After { AFTER_NOTHING, AFTER_RUN, AFTER_DEBUG };
    /* Where a debugging session goes from its first stop (the program loaded): on to its
     * breakpoints (Debug, IntelliJ's), to main (a step started it), to the cursor (Run to
     * cursor; main without code there). */
    enum StartGoal { START_FREE, START_MAIN, START_CURSOR };

    class Follower;

    IDEDocuments        *_documents;
    IDEBuilder          *_builder;
    UIDockArea          *_dock;
    IDEDebugSession      _session;
    IDECpuPanel         *_cpu;
    IDEDisassemblyPanel *_disassembly;
    IDEMemoryPanel      *_memory;
    IDEDebugPanel       *_debugPanel;    /* holds the three below */
    IDEVariablesPanel   *_variables;
    IDECallStackPanel   *_callStack;
    IDEWatchesPanel     *_watches;
    IDEBreakpointsPanel *_breakpointsPanel;
    IDERunPanel         *_run;
    IDEScreenPanel      *_screen;
    UIApplication       *_application;
    UICommandTable      *_commands;
    IDEBreakpoints       _breakpoints;
    IDESourceEdits       _edits;         /* since the program debugged was built */
    CoreArray            _followers;     /* Follower *: of each document's edits */
    CoreArray            _sent;          /* uint32_t: the ids last sent, in their order */
    IDEExtender          _extender;      /* a DOS extender's program being found */
    CoreArray            _extenderCode;  /* uint8_t: the condition of its MODE breakpoint */
    UIString             _startArguments;   /* those of the program being started */
    After                _after;         /* what the build is for */
    unsigned             _starts;  /* programs started (startCount) */
    After                _rerun;   /* how to start again once it has ended (restart) */
    StartGoal            _startGoal;     /* of the session started (kept for a restart) */
    bool                 _starting;      /* its first stop is pending */
    bool                 _temporary;     /* the emulator has the temporary breakpoint */
    const char          *_temporaryWhy;  /* what its stop is: "after the step", "at main" */
    bool                 _cursorInDisassembly;   /* Run to cursor's: an instruction */
    RdpAddress           _cursorAt;
    UIString             _cursorPath;    /* ... or a line */
    int                  _cursorLine;
    bool                 _lineStep;      /* a step by lines is going */
    bool                 _stepOut;       /* it is a step out (out of trampolines too) */
    int                  _stepFile, _stepLine, _stepRounds;
    bool                 _stepOver;
    IDEFrames            _frames;        /* the call stack of the stop */
    int                  _frame;         /* the frame chosen in it */
    unsigned             _framesStop;    /* the stop _frames is of */
    IDEValueCommands     _values;
    UIString             _settingValue;   /* the expression a row edited in place sets */
    IDEEvaluateDialog   *_evaluating;    /* Evaluate's, while it is open */
    UIStringList         _traced;        /* tracepoints' messages not said yet */
    bool                 _tracedPosted;  /* sayTraced is posted */

    static const Command *find(UICommandId id);
    void start(bool debug);
    void sendBreakpoints(bool withTemporary, const RdpAddress &temporary);
    void sendBreakpoints(bool withTemporary, const RdpBreak &temporary);
    bool extenderGoesOn(IDEDebugSession &s);
    bool cursorAddress(RdpAddress *out) const;
    void placeBreakpoints();
    void showStop();
    void showSource(int line, const UIString &file);
    int  lineAt(const RdpAddress &at, UIString *file) const;
    int  frameLine(UIString *file) const;
    int  nowLine(int line, const UIString *file) const;
    void follow(IDEEditorPage *page);
    void unfollow(IDEEditorPage *page);
    void textEdited(IDEEditorPage *page, const UITextChange &change);
    void readHits();
    void saveState() const;
    void markEditors();
    void updatePanels();
    void refreshFrames(bool again);
    bool mainAddress(RdpAddress *out) const;
    bool goByLine(bool over);
    bool lineStepGoesOn();
    bool inPrologue(RdpRange *out) const;
    void toggleLine(const char *path, int line);
    /* The breakpoints changed: to the emulator, the editors, the panels. */
    void breakpointsChanged();

    virtual void documentOpened(IDEEditorPage *page);
    virtual void documentClosing(IDEEditorPage *page);
    virtual void gutterClicked(UICodeEditor *editor, int line);

    virtual void buildEnded(const IDEBuild &build);
    virtual void debugStateChanged(IDEDebugSession &session);
    virtual void debugMessage(IDEDebugSession &session, const char *text);
    virtual void debugScreen(IDEDebugSession &session);
    virtual void debugTrace(IDEDebugSession &session, const uint8_t *records, size_t size);
    virtual void registersWritten();
    virtual void showInMemory(const RdpAddress &at);
    virtual bool number(const char *text, int64_t *out, UIString *why);
    virtual void frameChosen(int frame);
    /* IDEValueSource: the editor's tooltips while stopped (IntelliJ's). */
    virtual UIWidget *valueView(const char *expression);
    /* IDEValueCommands::Host */
    virtual bool focusedValue(IDEValueRef *out, IDEValuePanel **panel) const;
    virtual void showInDisassembly(const RdpAddress &at);
    virtual bool hasSourceAt(const RdpAddress &at) const;
    virtual void goToSourceAt(const RdpAddress &at);
    virtual void formatsChanged();
    virtual void leaving();

    /* Command actions and conditions. */
    void runRun();
    void runDebug();
    void runResumeOrStart();
    void runResume();
    void runPause() { _session.pause(); }
    void runStop() { _session.stop(); }
    static void startAgain(void *user);
    static void sayTraced(void *user);
    void        flushTraced();
    void runStepInto() { step(RDP_GO_STEP_INTO); }
    void runStepOver() { step(RDP_GO_STEP_OVER); }
    void runStepOut() { step(RDP_GO_STEP_OUT); }
    void runToggleBreakpoint();
    void runRunToCursor();
    void runGoToBreakpoint();
    void runEditBreakpoint();
    void runNewDataBreakpoint();
    void runNewPortBreakpoint();
    void runNewInterruptBreakpoint();
    void runBreakOnChange();
    bool canBreakOnChange() const;
    bool canEditBreakpoint() const;
    int  breakpointToEdit() const;
    bool editBreakpoint(int i, const char *title);
    void newBreakpoint(IDEBreakpointKind kind, const char *title, const char *what);
    void runEnableBreakpoint();
    void runRemoveBreakpoint();
    void runRemoveAllBreakpoints();
    void runEnableAllBreakpoints() { enableAll(true); }
    void runDisableAllBreakpoints() { enableAll(false); }
    void enableAll(bool enabled);
    bool onBreakpoint() const;
    bool hasBreakpoints() const { return _breakpoints.count() > 0; }
    bool canRunToCursor() const;
    void runArguments();
    void runCaptureInput();
    void runReleaseInput();
    bool canCapture() const;
    bool captured() const;
    void runAddWatch();
    void runAddToWatches();
    bool canAddToWatches() const;
    void runEvaluate();
    void runSetValue();
    /* Sets `expression` to the value `text` gives; says why not. */
    void setValue(const char *expression, const char *text);
    virtual void rowEdited(UITreeNode *node, const char *text);
    void runNewWatch();
    void runEditWatch();
    void runRemoveWatch();
    void addWatch(const char *expression);
    bool askExpression(const char *title, const char *text, UIString *out);
    void suggestedExpression(UIString *out) const;
    IDEValuePanel *valuePanel() const;
    bool canSetValue() const;
    bool onWatch() const;
    bool always() const { return true; }
    void step(RdpGoalKind kind);
    bool canStart() const;
    /* Run and Debug: also while the program runs (they start it again) */
    bool canRun() const { return canStart() || _session.active(); }
    /* Resume program: on from a stop, or a start */
    bool canResume() const { return canStart() || stopped(); }
    /* Run or Debug: on from a stop; while the program runs, it ends and starts again (run or
     * debugged as `debug` says); else it starts */
    void runOrRestart(bool debug);
    /* the program ends and starts again, its machine reset (`again`: run or debugged) */
    void restart(After again);
    virtual void screenSettingChanged();
    bool canStep() const { return canStart() || stopped(); }
    bool stopped() const { return _session.state() == IDE_DEBUG_STOPPED; }
    bool running() const { return _session.debugging() && _session.state() == IDE_DEBUG_RUNNING; }
    bool active() const { return _session.active(); }
    bool canToggle() const;
    bool hasSource() const;
    bool hasProject() const { return _builder->workspace()->project() != NULL; }
    bool inDisassembly() const;

    IDEDebugger(const IDEDebugger &);
    IDEDebugger &operator=(const IDEDebugger &);
};

#endif /* IDE_DEBUG_DEBUGGER_H */
