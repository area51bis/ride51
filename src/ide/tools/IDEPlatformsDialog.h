/*
 * ide/tools/IDEPlatformsDialog.h - Platforms and tools (tools.platforms,
 * D-054): the platforms on the left; on the right the chosen platform's
 * tools (those whose descriptor names it, IDEToolInfo::platform), its
 * compilers and tools apart from its libraries (D-067), and, for the one
 * chosen in either list, what it is, the version offered, the download,
 * its licence, what it works with (a library: the toolchains that link it
 * and the libraries it needs; a compiler: the libraries its programs can
 * use; IDEToolchains says both), its state and where it is; Install
 * (Update when an older version is installed), Uninstall, Locate... (a
 * folder chooser: D-042's configured path) and Forget my path; while
 * installing, the phase and progress, and the Install button is Cancel.
 * Below, the catalog (D-097): whether every file of it was read, else how
 * many were left out and the first one's problem; Catalog problems... shows
 * them all (file, line and why). It fits the classic 80 x 25 screen.
 *
 * Install shows the licence and asks first. A library installed that needs
 * another not found (JGMOD, Allegro) offers that one next, with its licence.
 * The installation belongs to the dialog: closing it while one runs asks
 * whether to cancel it (No keeps the dialog open).
 *
 * Questions go through ask() and chooseFolder(), virtual so tests answer
 * them.
 *
 * Ownership: the caller owns the dialog; it does not own `tools`.
 */
#ifndef IDE_TOOLS_PLATFORMS_DIALOG_H
#define IDE_TOOLS_PLATFORMS_DIALOG_H

#include "ide/tools/IDEToolInstall.h"
#include "ide/tools/IDETools.h"
#include "ui/UITimer.h"
#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UIListBox.h"
#include "ui/widgets/UIProgressBar.h"
#include "ui/widgets/UIStaticText.h"

class IDEPlatformsDialog : public UIDialog, private UITimerClient, private IDEToolInstallListener {
public:
    enum { MAX_TOOLS = 16, PROGRESS_MS = 100 };

    IDEPlatformsDialog(IDETools *tools, AppLoop *loop);
    virtual ~IDEPlatformsDialog();

    virtual bool onNotify(const UINotification &n);

    /* For tests and the IDE. */
    UIListBox      *platforms() const { return _platforms; }
    UIListBox      *toolList() const { return _toolList; }
    UIListBox      *libraryList() const { return _libraryList; }
    IDEToolInstall &installation() { return _install; }
    /* The chosen tool, or NULL. */
    const IDEToolInfo *selectedTool() const;
    /* Chooses `tool` and the first platform it belongs to. */
    void select(const IDEToolInfo &tool);
    /* What the details show (state, where, progress). */
    const UIString &stateText() const { return _state->text(); }
    const UIString &whereText() const { return _where->text(); }
    const UIString &worksText() const { return _works->text(); }
    const UIString &progressText() const { return _progressText->text(); }
    const UIString &catalogText() const { return _catalog->text(); }
    UIButton *installButton() const { return _installButton; }
    UIButton *uninstallButton() const { return _uninstall; }
    UIButton *forgetButton() const { return _forget; }
    UIButton *catalogButton() const { return _catalogProblems; }

protected:
    /* A question in a message box over the dialog (UIMessageButtons). */
    virtual UICommandId ask(const char *title, const char *text, unsigned buttons);
    /* A folder chosen in the file chooser; false if cancelled. */
    virtual bool chooseFolder(const char *title, UIString *folder);
    virtual bool canEnd(UICommandId result);
    /* After `installed` was installed: the first library it needs that is not found,
     * chosen and offered (asked, with its licence); nothing when all are there. */
    void offerNeeded(const IDEToolInfo &installed);

private:
    IDETools          *_tools;
    AppLoop           *_loop;
    IDEToolInstall     _install;
    UITimer            _timer;
    UIListBox         *_platforms;
    UIListBox         *_toolList;
    UIListBox         *_libraryList;
    UIStaticText      *_about;
    UIStaticText      *_version;   /* and the download */
    UIStaticText      *_license;
    UIStaticText      *_works;
    UIStaticText      *_state;
    UIStaticText      *_where;
    UIStaticText      *_catalog;
    UIButton          *_installButton;
    UIButton          *_uninstall;
    UIButton          *_mine;
    UIButton          *_forget;
    UIButton          *_catalogProblems;
    UIProgressBar     *_progress;
    UIStaticText      *_progressText;
    const IDEToolInfo *_shown[MAX_TOOLS];       /* the compilers and tools */
    int                _shownCount;
    const IDEToolInfo *_libraries[MAX_TOOLS];   /* the libraries */
    int                _libraryCount;
    bool               _libraryChosen;          /* the details are the libraries' list's */

    void fillTools();
    void showTool();
    void showWorks(const IDEToolInfo &tool);
    void showProgress();
    void startInstall();
    /* Asks (`why` first, then the licence) and installs `tool`. */
    void install(const IDEToolInfo &tool, const char *why);
    void uninstall();
    void useMine();
    void forget();
    void showCatalog();
    void catalogProblems();

    virtual void onTimer(UITimer &timer);
    virtual void installFinished(IDEToolInstall &install, const CoreError &error);
};

#endif /* IDE_TOOLS_PLATFORMS_DIALOG_H */
