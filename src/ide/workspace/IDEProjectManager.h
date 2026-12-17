/*
 * ide/workspace/IDEProjectManager.h - Projects in the IDE (D-055, D-105):
 * their commands, the Project menu, File ▸ Recent projects, the toolbar's
 * run configuration list, and the Project panel.
 *
 * Commands (one definition each, ui-map.md):
 *   project.new        New project...        IDENewProjectDialog, then
 *                                            IDEWorkspace::create; the
 *                                            first source opens
 *   project.open       Open project...       the file chooser on ride51.json
 *                      (Ctrl+Shift+O, Visual Studio's and NetBeans')
 *   project.close      Close project
 *   project.recent.<file>                    opens a recent project
 *                                            (IDERecentProjects; one
 *                                            command per file, made when
 *                                            listed: "name (folder)")
 *   project.buildConfig.<name>               the active build configuration
 *   project.target.<name>                    the active target (D-093)
 *   project.runConfig.<name>                 the active run configuration
 *                                            (checked: the active one; one
 *                                            command per name, made when a
 *                                            project has it)
 *   project.settings   Project settings...   IDEProjectSettingsDialog; OK
 *                                            writes ride51.json
 *   project.trust      Trust project         the open project, in safe mode,
 *                                            becomes trusted (D-114)
 * createMenu() makes the Project menu: Build configuration ▸, Target ▸,
 * Run configuration ▸, Project settings (Visual Studio's: what the open
 * project is; New, Open and Close are File's). The submenus hold the open
 * project's entries of their lists, filled again whenever the project
 * changes ("No project open" without one). createRecentMenu() makes File ▸
 * Recent projects, the projects there are of the list ("No recent
 * projects" without one). createRunList() makes the toolbar's list of
 * run configurations (IDEActiveList, IntelliJ's).
 *
 * Trust (D-114, IntelliJ's): a project from a folder not trusted
 * (IDETrustedProjects) asks first, "Trust and open project?": Trust
 * project opens it trusted and adds its folder to the list; Preview in
 * safe mode opens it not trusted (nothing of it runs: no external command,
 * no build until it is trusted; "[safe mode]" in the Project panel);
 * Don't open leaves everything as it was. A project made with New project
 * is trusted, and so is one trusted later (Trust project, or Build's
 * question: IDEBuilder).
 *
 * Opening, making or closing a project closes the documents open first
 * (IntelliJ's: they are the project's), asking about their changes; Cancel
 * leaves everything as it was. A project that cannot be read is told with its line and
 * column. Questions and choices go through virtual methods so tests
 * answer them.
 *
 * Ownership: the dock area owns the panel; the caller owns the menu it
 * gets; the manager owns neither the workspace nor the documents.
 * Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_PROJECT_MANAGER_H
#define IDE_WORKSPACE_PROJECT_MANAGER_H

#include "ide/workspace/IDENewProjectDialog.h"
#include "ide/workspace/IDEProjectPanel.h"
#include "ide/workspace/IDEProjectSettingsDialog.h"
#include "ide/workspace/IDERecentProjects.h"
#include "ide/workspace/IDETrustedProjects.h"
#include "ui/dock/UIDockArea.h"

class IDEProjectManager : public UICommandHandler, private IDEWorkspaceListener {
public:
    /* The answers to "Trust and open project?" (askTrust). */
    enum TrustAnswer { TRUST_PROJECT, SAFE_MODE, DONT_OPEN };

    /* Adds its commands to `commands` and its panel to `dock`. */
    IDEProjectManager(IDEWorkspace *workspace, IDEDocuments *documents, UIDockArea *dock,
                      UICommandTable &commands);
    virtual ~IDEProjectManager();

    IDEProjectPanel *panel() const { return _panel; }
    /* The Project menu (owned by the caller; the manager fills its
     * submenus while it lives). */
    UIMenu          *createMenu(const char *label);
    /* File ▸ Recent projects (owned by the caller; filled while the manager lives). */
    UIMenu          *createRecentMenu(const char *label);
    /* The toolbar's run configuration list (owned by the caller, let go by the manager when
     * it goes). */
    UIWidget        *createRunList();
    /* Where the recent projects are kept (IDERecentProjects::setFile). */
    void             setRecentFile(const char *path);
    const IDERecentProjects &recent() const { return _recent; }
    /* The trusted projects (their file and RIDE51's examples set by the application). */
    IDETrustedProjects &trustedProjects() { return _trusted; }

    /* Opens the project of `file` (ride51.json), telling what is wrong. */
    bool openProject(const char *file);
    /* Project settings on tab `tab` (Run ▸ Edit configurations: TAB_RUN); a project must be
     * open. */
    void openSettings(IDEProjectSettingsDialog::Tab tab);

    /* UICommandHandler */
    virtual bool commandEnabled(UICommandId id);
    virtual bool commandChecked(UICommandId id);
    virtual void commandExecute(UICommandId id);

protected:
    /* "Trust and open project?" for the project of `file` (see above). */
    virtual TrustAnswer askTrust(const char *file);
    /* The New project dialog, answered; false if cancelled. */
    virtual bool askNewProject(IDENewProjectSpec *spec);
    /* A project file chosen in the file chooser; false if cancelled. */
    virtual bool chooseProject(UIString *file);
    /* The Project settings dialog run on `dialog`: true for OK. */
    virtual bool editSettings(IDEProjectSettingsDialog &dialog);
    virtual void tell(const char *title, const char *text);

private:
    struct Command;
    static const Command COMMANDS[];

    IDEWorkspace    *_workspace;
    IDEDocuments    *_documents;
    UIDockArea      *_dock;
    UICommandTable  &_commands;
    IDEProjectPanel *_panel;
    UIMenu          *_listMenus[IDE_LIST_COUNT];   /* the menu's, while the menu lives */
    UIMenu          *_recentMenu;                  /* File ▸ Recent projects, or NULL */
    IDEActiveList   *_runList;                     /* the toolbar's, or NULL */
    IDERecentProjects _recent;
    IDETrustedProjects _trusted;
    UIString         _lastLocation;

    static const Command *find(UICommandId id);
    void fillMenus();
    /* The recent projects there are, as commands, into `menu` ("No recent projects": none). */
    void addRecent(UIMenu *menu);
    void fillRecent();
    /* The recent project a "project.recent." command opens ("" for another command). */
    static const char *recentFile(UICommandId id);
    /* The entry a "project.buildConfig."/"project.target."/"project.runConfig." command
     * names, its list in `list`; or -1. */
    int  entryOf(UICommandId id, IDEProjectList *list) const;

    virtual void workspaceChanged(IDEWorkspace &workspace, unsigned what);

    /* Command actions and conditions. */
    void runNew();
    void runOpen();
    void runClose();
    bool closeDocuments();
    void runSettings() { openSettings(IDEProjectSettingsDialog::TAB_GENERAL); }
    void runSelectIn();
    bool canSelectIn() const;
    bool always() const { return true; }
    bool hasProject() const { return _workspace->project() != NULL; }
    void runTrust() { _workspace->trust(); }
    bool canTrust() const { return hasProject() && !_workspace->trusted(); }

    IDEProjectManager(const IDEProjectManager &);
    IDEProjectManager &operator=(const IDEProjectManager &);
};

#endif /* IDE_WORKSPACE_PROJECT_MANAGER_H */
