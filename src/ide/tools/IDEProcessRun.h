/*
 * ide/tools/IDEProcessRun.h - One external program run in the background
 * (05 §6, 02 §7): a worker thread starts it (plat/process) and reads its
 * output; the listener hears it on the UI thread.
 *
 * The worker adds what the program writes (stdout and stderr merged, in
 * order) to a buffer it shares with the UI thread, and a timer of the app
 * loop takes it from there every POLL_MS while the program runs, so a
 * chatty tool costs one delivery per tick, never one task per chunk, and
 * nothing runs on the UI thread when no program does. A timer, not tasks
 * posted to the loop: deleting the run cancels it, so nothing is ever
 * left behind in the loop's queue. After the last output, processFinished
 * tells the exit code, whether it was cancelled, or why it could not
 * start.
 *
 * cancel() kills the program and its children; the end is still told.
 * Deleting a run that is going kills it and waits for its thread; nothing
 * is told after that.
 *
 * Ownership: the run owns its thread and the state it shares with it.
 * Thread-safety: UI thread only (the loop's thread).
 */
#ifndef IDE_TOOLS_PROCESS_RUN_H
#define IDE_TOOLS_PROCESS_RUN_H

#include "app/loop.h"
#include "plat/shared.h"
#include "ui/UIStringList.h"

class IDEProcessRun;

class IDEProcessRunListener {
public:
    virtual ~IDEProcessRunListener();
    virtual void processOutput(IDEProcessRun &run, const char *data, size_t length) = 0;
    /* `error` says why it did not start (CORE_STATUS_OK if it ran). The
     * run is over when this is called: it may start another. */
    virtual void processFinished(IDEProcessRun &run, int exitCode, bool cancelled,
                                 const CoreError &error) = 0;
};

class IDEProcessRun {
public:
    enum { POLL_MS = 15 };

    explicit IDEProcessRun(AppLoop *loop);
    ~IDEProcessRun();

    /* Splits a command line as a user types it: words separated by blanks,
     * "double quotes" keep blanks in one ("" is an empty word). */
    static void splitArguments(const char *text, UIStringList *out);

    /* Starts `arguments` (the program first) in `workingDir`, its
     * environment the IDE's with `environment` ("NAME=value") over it, given
     * `shared` (memory it opens by its handle; NULL: none, the caller keeps it while it
     * runs). False if one is still going. */
    bool start(const UIStringList &arguments, const UIStringList &environment,
               const char *workingDir, IDEProcessRunListener *listener,
               PlatShared *shared = NULL);
    bool running() const { return _shared != NULL; }
    void cancel();

private:
    struct Shared;

    AppLoop               *_loop;
    Shared                *_shared;
    IDEProcessRunListener *_listener;
    AppTimerId             _timer;

    static int  work(void *shared);
    static void onTimer(void *run);
    void        poll();
    /* Waits for the worker and frees what it shared. */
    void        finish();

    IDEProcessRun(const IDEProcessRun &);
    IDEProcessRun &operator=(const IDEProcessRun &);
};

#endif /* IDE_TOOLS_PROCESS_RUN_H */
