/*
 * ide/build/IDEBuild.h - The build engine (05 §5, D-055): a project's
 * program or a loose file, through one engine.
 *
 * start() plans the request (IDEBuildPlan) and runs its steps in order in
 * the background (IDEProcessRun), each only if it is not up to date
 * (IDEBuildRecord: its command and the files it read), the state kept in
 * the objects' directory. A compile that fails does not stop the others;
 * the link runs only if every compile succeeded. After a good build the
 * IDE makes the program of the toolchain's when the plan says so (the
 * Spectrum's TR-DOS disk of its tape: only when the tape is newer), and
 * the program and the resources are copied into `dist` (what changed).
 * Before the steps, Z51's resources' module (D-143) is written in the
 * build's directory when its text changed (the compiler's dependencies
 * see its time). The
 * listener hears, on the UI thread, every line of the build's output,
 * each with its severity and the diagnostic it made or explains
 * (IDEDiagnostics), all the steps' together:
 *   - the build's own lines: what is built with which toolchain, where
 *     each tool was found, and for each step that runs what it does and
 *     its command line;
 *   - the tools' lines as they come (a line is told once complete; a line
 *     that is not UTF-8 is read as CP437, the DOS tools' code page);
 *   - the result last: "Build succeeded: cosmic.exe (2 built, 3 up to
 *     date, 0.4 s)", "Up to date: cosmic.exe", the errors and warnings,
 *     why it could not run, or "Build cancelled".
 * Then buildFinished. A build that cannot start (its plan says why) tells
 * its lines and finishes inside start(). A build started `after` another
 * (Build all targets) goes on with its output: its lines are numbered after
 * the other's and its diagnostics added to the other's (its result counts
 * its own).
 *
 * Limits: one build at a time; the steps run one after the other (not in
 * parallel); files are copied into dist, never removed from it.
 * Ownership: owns its plan, state, process run and diagnostics.
 * Thread-safety: UI thread only.
 */
#ifndef IDE_BUILD_BUILD_H
#define IDE_BUILD_BUILD_H

#include "ide/build/IDEBuildPlan.h"
#include "ide/build/IDEBuildRecord.h"
#include "ide/build/IDEDiagnostics.h"
#include "ide/tools/IDEProcessRun.h"

class IDEBuild;

class IDEBuildListener {
public:
    virtual ~IDEBuildListener();
    /* Line `index` (from 0) of the output; `diagnostic`: the index of the
     * diagnostic it made or explains, or -1. */
    virtual void buildLine(IDEBuild &build, int index, CoreStr text, IDESeverity severity,
                           int diagnostic) = 0;
    virtual void buildFinished(IDEBuild &build) = 0;
};

enum IDEBuildState {
    IDE_BUILD_IDLE,        /* nothing built yet */
    IDE_BUILD_RUNNING,
    IDE_BUILD_SUCCEEDED,
    IDE_BUILD_FAILED,      /* errors, a tool that failed or could not run */
    IDE_BUILD_CANCELLED
};

class IDEBuild : private IDEProcessRunListener {
public:
    IDEBuild(AppLoop *loop, const IDETools &tools);
    virtual ~IDEBuild();

    /* Builds `request`, telling `listener`; `after` the last build, going on with its
     * output and diagnostics (see above). False if a build is still going (nothing is
     * told then). */
    bool start(const IDEBuildRequest &request, IDEBuildListener *listener, bool after = false);
    void cancel();
    /* Where a build copies `program` in `dist` (`program` itself without a dist): what Run
     * runs. */
    static void distProgram(const UIString &dist, const UIString &program, UIString *out);
    bool running() const { return _state == IDE_BUILD_RUNNING; }

    IDEBuildState              state() const { return _state; }
    const IDEBuildPlan        &plan() const { return _plan; }
    const IDEToolchain        *toolchain() const { return _plan.toolchain(); }
    /* The file the program was built from (a loose file, or main). */
    const UIString            &source() const { return _source; }
    /* The program (empty until the plan is made), its symbols and lines
     * for the debugger (empty when the toolchain makes none). */
    const UIString            &output() const { return _plan.output(); }
    const UIString            &symbols() const { return _plan.symbols(); }
    const UIString            &lines() const { return _plan.lines(); }
    /* What Run and Debug run: the program's copy in dist (D-053), or the
     * program where it was built when the request has no dist. */
    const UIString            &program() const { return _program; }
    const IDEDiagnosticParser &diagnostics() const { return _parser; }
    int                        lineCount() const { return _lines; }
    uint64_t                   durationNs() const { return _durationNs; }
    /* Of the last build: steps that ran, and that were up to date. */
    int                        built() const { return _built; }
    int                        upToDate() const { return _upToDate; }

private:
    const IDETools      &_tools;
    IDEProcessRun        _run;
    IDEBuildPlan         _plan;
    IDEBuildRecord       _record;
    IDEDiagnosticParser  _parser;
    IDEBuildListener    *_listener;
    UIString             _source;
    UIString             _dist;
    UIString             _program;
    UIStringList         _copyFrom;   /* the resources copied into dist, and where */
    UIStringList         _copyTo;
    UIStringList         _includeDirs;   /* absolute: where MASM includes are found */
    CoreStrBuf           _partial;       /* the tool's line not yet complete */
    IDEBuildState        _state;
    int                  _step;          /* the step running, or the next */
    int                  _errorsBefore;  /* the parser's errors when it started */
    int                  _errorsAtStart, _warningsAtStart;   /* the parser's when the build
                                                              * started (after another's) */
    bool                 _failed;        /* a step failed */
    UIString             _failure;       /* why the first step failed without diagnostics */
    bool                 _planned;       /* the plan was made: the record is the build's */
    int                  _built, _upToDate;   /* steps, a chain's THEN steps not counted */
    UIStringList         _written;       /* the files this build wrote: steps' outputs, the
                                            program converted */
    int                  _previous;      /* how the step before ended (STEP_*, IDEBuild.cpp):
                                            a THEN step goes on with it */
    int                  _lines;
    uint64_t             _startNs;
    uint64_t             _durationNs;

    void tell(const char *text, IDESeverity severity);
    void tellTools();
    void toolLine(const char *data, size_t length);
    void next();
    bool runStep(const IDEPlannedStep &step);
    void stepDone(const IDEPlannedStep &step);
    bool writeList(const IDEPlannedStep &step, CoreError *err);
    bool made(UIString *why) const;
    bool convert(UIString *why);
    bool copyToDist(UIString *why);
    void end(IDEBuildState state, const char *why);

    virtual void processOutput(IDEProcessRun &run, const char *data, size_t length);
    virtual void processFinished(IDEProcessRun &run, int exitCode, bool cancelled,
                                 const CoreError &error);

    IDEBuild(const IDEBuild &);
    IDEBuild &operator=(const IDEBuild &);
};

#endif /* IDE_BUILD_BUILD_H */
