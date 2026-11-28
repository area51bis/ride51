/*
 * ide/tools/IDEToolInstall.h - Installing a tool from the IDE's catalog
 * (D-054), in the background, and uninstalling one.
 *
 * A worker thread does it all, in phases the window shows:
 *   1. downloading: the system's curl (a process, as the toolchains are,
 *      D-013) writes <tools>/.download/<id>.part: HTTPS only, redirects
 *      followed, a failure on HTTP errors; its size must be the catalog's;
 *   2. checking: its SHA-256 must be the catalog's;
 *   3. unpacking: IDEToolArchive into <tools>/.download/<id>.new, then the
 *      tool's program must be there (bin/program), then the manifest
 *      (IDE_TOOL_MANIFEST) is written;
 *   4. placing: what was in <tools>/<id> moves aside, the new one is
 *      renamed into place, the old one removed.
 * Whatever fails or is cancelled leaves <tools>/<id> as it was and removes
 * the download and the half-unpacked directory.
 *
 * The UI thread hears the end through a timer of the app loop (as
 * IDEProcessRun), and reads the progress (phase, done, total) whenever it
 * likes. One installation at a time per object; deleting one that runs
 * cancels it and waits for its thread.
 *
 * Ownership: owns its thread and the state it shares with it. Thread-
 * safety: UI thread only.
 */
#ifndef IDE_TOOLS_TOOL_INSTALL_H
#define IDE_TOOLS_TOOL_INSTALL_H

#include "app/loop.h"
#include "core/status.h"
#include "ide/tools/IDETools.h"

class IDEToolInstall;

class IDEToolInstallListener {
public:
    virtual ~IDEToolInstallListener();
    /* The installation is over: `error` is CORE_STATUS_OK if the tool is in
     * place, CORE_STATUS_CANCELLED if cancelled. It may start another. */
    virtual void installFinished(IDEToolInstall &install, const CoreError &error) = 0;
};

class IDEToolInstall {
public:
    enum Phase {
        DOWNLOADING,
        CHECKING,
        UNPACKING,
        PLACING
    };
    enum { POLL_MS = 50 };

    /* `installDir`: <program dir>/tools. */
    IDEToolInstall(AppLoop *loop, const char *installDir);
    ~IDEToolInstall();

    /* Starts installing `tool` from `download` (both must outlive the
     * installation; the catalog's are static). False if one is going. */
    bool start(const IDEToolInfo &tool, const IDEToolDownload &download,
               IDEToolInstallListener *listener);
    bool running() const { return _shared != NULL; }
    void cancel();
    const IDEToolInfo *tool() const { return _tool; }

    /* The progress: the phase, and bytes done of total in it (total 0:
     * not known). Only while running. */
    Phase    phase() const;
    uint64_t done() const;
    uint64_t total() const;

    /* Tests: also file:// URLs (never offered by the catalog). */
    void setAllowFileUrls(bool allow) { _allowFileUrls = allow; }

    /* Removes from <installDir>/<id> every file and directory its manifest
     * lists (directories only when left empty), then the manifest and the
     * directory if empty. CORE_STATUS_NOT_FOUND if the IDE did not install
     * it there. */
    static CoreStatus uninstall(const char *installDir, const IDEToolInfo &tool,
                                CoreError *err);

    /* What the worker shares with the UI thread (internal to the .cpp). */
    struct Shared;

private:
    AppLoop                *_loop;
    UIString                _installDir;
    Shared                 *_shared;
    const IDEToolInfo      *_tool;
    IDEToolInstallListener *_listener;
    AppTimerId              _timer;
    bool                    _allowFileUrls;

    static int  work(void *shared);
    static void onTimer(void *install);
    void        poll();
    void        finish();

    IDEToolInstall(const IDEToolInstall &);
    IDEToolInstall &operator=(const IDEToolInstall &);
};

#endif /* IDE_TOOLS_TOOL_INSTALL_H */
