/*
 * ide/debug/IDEDebugSession.h - A program run in its platform's emulator,
 * and debugged through the RIDE51 debug protocol (D-050, 08 §3).
 *
 * The emulators are separate programs beside the IDE's (IDEEmulators: for
 * each platform, the program and its arguments to run a program and to run
 * it for a debugger, and the settings it takes). Debugging, the emulator says on
 * its output "<name>: debug port N" and waits; the session connects with
 * the token it gave, learns the target's description and where the
 * program was loaded (MODULE: the symbols are moved there; their banked
 * code is looked up through the target's TRANSLATE, D-110), and then
 * follows its events (STOPPED, ENDED, FRAME): a thread waits on the
 * connection and raises a signal of the app loop the moment something
 * comes (no wait for a timer: a picture shows at once), a timer looks too. The
 * emulator's own lines (why it could not run) go to the listener.
 *
 * Requests (registers, memory, disassembly) are the client's and wait for
 * their answer: a few tens of microseconds.
 *
 * The emulator's screen (D-051): in its own window, or in the IDE (the
 * setting run.screen, "panel" by default): then the session gives the
 * emulator memory shared with it (plat/shared.h, rdp_screen.h: --screen)
 * where it draws its pictures, the Screen panel shows them (takeFrame)
 * and sends the user's keys and mouse (input); the emulator is connected
 * to also when the program only runs (it goes on at once from its first
 * instruction: not debugging, no stop is told).
 *
 * Limits: MS-DOS (ride-dos) and the Spectrum 48K and 128K (ride-zx: a snapshot,
 * or a tape that the model's ROM loads); one session at a time.
 * Ownership: owns the emulator's process, the connection and the symbols.
 * Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_DEBUG_SESSION_H
#define IDE_DEBUG_DEBUG_SESSION_H

#include "ide/config/IDESettings.h"
#include "ide/debug/IDESymbols.h"
#include "ide/tools/IDEProcessRun.h"
#include "plat/shared.h"
#include "rdp/rdp_client.h"
#include "rdp/rdp_screen.h"

class IDEDebugSession;

/* A file of the program's symbols, its reader (IDESymbols), where the tool that wrote it
 * ran (its relative file names are from there; NULL: as they are) and the source the tool
 * built (for a file that does not name it: asm6f's listing; NULL: none). */
struct IDESymbolSource {
    const char *path;
    const char *format;
    const char *dir;
    const char *source;
};

enum IDEDebugState {
    IDE_DEBUG_IDLE,       /* nothing runs */
    IDE_DEBUG_STARTING,   /* the emulator is starting */
    IDE_DEBUG_RUNNING,
    IDE_DEBUG_STOPPED,    /* stopped for the debugger */
    IDE_DEBUG_ENDED       /* the program or the emulator ended */
};

class IDEDebugListener {
public:
    virtual ~IDEDebugListener();
    /* The state changed (see state(), stopReason(), position()). */
    virtual void debugStateChanged(IDEDebugSession &session) = 0;
    /* A line from the emulator itself (its errors). */
    virtual void debugMessage(IDEDebugSession &session, const char *text) = 0;
    /* A new picture of the screen came (currentFrame); by default nothing. */
    virtual void debugScreen(IDEDebugSession &session);
    /* Tracepoints were met, the program going on: `records` as the TRACE event's (rdp_wire.h),
     * valid during the call; by default nothing. */
    virtual void debugTrace(IDEDebugSession &session, const uint8_t *records, size_t size);
};

class IDEDebugSession : private IDEProcessRunListener, private IDEBankMap {
public:
    enum { POLL_MS = 10 };

    explicit IDEDebugSession(AppLoop *loop);
    AppLoop *loop() const { return _loop; }
    virtual ~IDEDebugSession();

    /* Runs `program` (absolute) in the emulator of `platform`; with
     * `debug`, for the debugger, stopped at its first instruction (then
     * the symbols of `sources` are read). False (with why) if it cannot
     * start or a session is going. */
    bool start(const char *platform, const char *program, bool debug,
               const IDESymbolSource *sources, unsigned count, IDEDebugListener *listener,
               UIString *why);
    /* Ends the program and the emulator. */
    void stop();

    IDEDebugState state() const { return _state; }
    bool          debugging() const { return _client != NULL && _debug; }
    /* A program runs (or is stopped), or its emulator has not ended yet. */
    bool          active() const { return _state == IDE_DEBUG_STARTING ||
                                          _state == IDE_DEBUG_RUNNING ||
                                          _state == IDE_DEBUG_STOPPED || _run.running(); }

    /* While debugging: */
    bool go(RdpGoalKind kind, const RdpRange *ranges = NULL, unsigned count = 0);
    bool pause();
    bool setBreakpoints(const RdpBreakpoint *list, unsigned count);
    RdpClient            *client() const { return _client; }
    /* Stops since the session started: a new one tells panels to compare
     * with the stop before. */
    unsigned              stops() const { return _stops; }
    /* While stopped: writes register `index` (the position follows it);
     * false (with why) if the target refuses. */
    bool                  setRegister(unsigned index, const RdpValue &value, UIString *why);
    const RdpDescription *description() const { return _description; }
    const IDESymbols     &symbols() const { return _symbols; }

    /* The last stop. */
    RdpStop           stopReason() const { return _stop; }
    uint32_t          stopBreakpoint() const { return _breakpoint; }
    /* A stop at a breakpoint: its hits, and whether its condition could not be evaluated. */
    uint32_t          stopHits() const { return _stopHits; }
    bool              conditionError() const { return _conditionError; }
    const RdpAddress &position() const { return _position; }
    int               exitCode() const { return _exitCode; }
    /* The CPU shown and stepped (RdpView.cpu: the Mega Drive's Z80 is 1): the one that
     * stopped, or the one chosen; choosing another while stopped moves the position to where
     * its code is (false if it cannot be read). */
    unsigned          cpu() const { return _cpu; }
    bool              selectCpu(unsigned cpu);

    /* Without the emulator's window (tests, machines without a display). */
    void setHeadless(bool headless) { _headless = headless; }
    /* Without the emulator's sound (tests). */
    void setMuted(bool muted) { _muted = muted; }
    /* Whether the screen is the IDE's (D-051's integrated mode; the setting run.screen). */
    void setIntegrated(bool integrated) { _integrated = integrated; }
    /* The screen of the session (integrated, not headless): its newest picture, taken when
     * the listener is told (debugScreen); NULL when none. */
    const uint32_t *currentFrame(RdpScreenFrame *frame) const;
    unsigned        frameStride() const { return RDP_SCREEN_MAX_WIDTH; }
    bool            hasScreen() const { return _screenShown; }
    /* The user's keys and mouse over the screen, to the emulator (while it runs too). */
    bool            input(const RdpInput *list, unsigned count);
    /* The program's command line for the next start, split by
     * IDEProcessRun::splitArguments. */
    void setProgramArguments(const char *text);
    /* The settings the next start runs with: the emulator's arguments
     * that follow from them (zx.machine: ride-zx --machine). */
    void setSettings(const IDEResolvedConfig &config);
    /* Whether the MODULE event moves the symbols to the program's base (by default); not for a
     * DOS extender's program, whose objects are found later (IDEExtender). */
    void setRelocating(bool relocating) { _relocating = relocating; }
    /* The program's objects were found: the symbols move as `rows` say. */
    void relocateSymbols(const IDERelocation *rows, unsigned count)
    {
        _symbols.relocate(rows, count);
    }
    /* The sources the program's objects were built from: lines the linker names by an object
     * are named by its source (IDESymbols::nameSources). */
    void setSourceNames(const UIStringList &objects, const UIStringList &sources)
    {
        _objects.assign(objects);
        _sources.assign(sources);
    }
    /* Whether the global `v` is the program's: declared in one of the sources it was built
     * from (setSourceNames), or where the symbols do not say (the Variables panel shows these
     * only; a library's globals are still reached by expressions and watches). */
    bool ownGlobal(const IDEVariable &v) const;
    /* Where the sources of the libraries the program uses are (IDESymbols::mapSources). */
    void setSourceRoots(const UIStringList &prefixes, const UIStringList &roots)
    {
        _sourcePrefixes.assign(prefixes);
        _sourceRoots.assign(roots);
    }

private:
    AppLoop              *_loop;
    IDEProcessRun         _run;
    IDEDebugListener     *_listener;
    RdpClient            *_client;
    const RdpDescription *_description;
    IDESymbols            _symbols;
    UIStringList          _symbolPaths, _symbolFormats, _symbolDirs, _symbolSources,
                          _programArguments, _settingArguments;
    UIStringList          _objects, _sources;
    UIStringList          _sourcePrefixes, _sourceRoots;
    UIString              _token;
    CoreStrBuf            _line;   /* the emulator's line not yet complete */
    IDEDebugState         _state;
    RdpStop               _stop;
    uint32_t              _breakpoint;
    uint32_t              _stopHits;
    bool                  _conditionError;
    RdpAddress            _position;
    unsigned              _cpu;
    int                   _exitCode;
    unsigned              _stops;
    AppTimerId            _timer;
    bool                  _headless;
    bool                  _relocating;
    bool                  _integrated;
    bool                  _muted;
    bool                  _debug;          /* this session debugs (else it only runs) */
    PlatShared           *_screen;         /* the screen's memory, kept for the next ones */
    RdpScreenReader       _reader;
    bool                  _screenShown;    /* this session's screen is the IDE's */

    void setState(IDEDebugState state);
    bool openScreen();
    void emulatorLine(const char *line);
    void connect(uint16_t port);
    void disconnect();
    void event(const RdpEvent &e);
    static void poll(void *user);
    virtual void processOutput(IDEProcessRun &run, const char *data, size_t length);
    virtual void processFinished(IDEProcessRun &run, int exitCode, bool cancelled,
                                 const CoreError &error);
    virtual bool bankOf(const RdpAddress &cpu, unsigned space, RdpAddress *out) const;

    IDEDebugSession(const IDEDebugSession &);
    IDEDebugSession &operator=(const IDEDebugSession &);
};

#endif /* IDE_DEBUG_DEBUG_SESSION_H */
