/*
 * ide/workspace/IDEProjectSettingsDialog.h - Project settings (D-055,
 * reorganized by D-072, targets by D-093; Project ▸ Project settings...),
 * a tab for each thing a setting can belong to:
 *   - General: what the project is, the same for all its configurations
 *     and targets: its name, main, sources, resources and dist, and its
 *     tools (the toolchain, the assembler: the Tools category);
 *   - Build: "Configuration: [All configurations | debug (active) | ...]"
 *     and "Target: [All targets | zx48: ZX Spectrum (active) | ...]", each
 *     with New..., Rename..., Remove, as Visual Studio's property pages
 *     (Configuration and Platform); below, a page each of Build, Platform
 *     and Tool options for what they choose: the project's own settings
 *     (both All), a configuration's (All targets), a target's (All
 *     configurations) or a target's own for a configuration (both chosen);
 *   - Run: "Run configuration: [Default (active) | ...]" with New...,
 *     Rename..., Remove; below, how the program runs (run.*: the
 *     arguments, the screen, the machine the emulator gives it), over the
 *     active build configuration and target;
 *   - Resources (D-156): "Target: [All targets | SNES | pal: SNES | ...]"
 *     (IDEResourceTargetList); below, a page each kind of resource
 *     (Images, Palettes, Binary files: IDEResourcePages), its properties
 *     every resource of it takes unless the resource says otherwise;
 *   - Code Style: the project's code style (IDECodeStylePage), of every
 *     language or of one, over the IDE's (Settings ▸ Code Style).
 *
 *   ┌General┬Build┬Run┬Resources┬Code Style┐
 *   │ Configuration: [debug (active)          v]  New...  Rename...  Remove
 *   │ Target:        [zx48: ZX Spectrum (active) v]  New...  Rename...  Remove
 *   │ ┌Build┬Platform┬Tool options┐
 *   │ │ Optimization      [None (best for debu v]  project        Reset
 *   │ ...
 *                                                         [ OK ] [Cancel]
 *
 * The pages are those of a platform's settings: the Build tab's of the
 * target chosen (with All targets, the active one's), the others' of the
 * active target. Each value shows whether it is set in that layer or
 * inherited, and from where ("default", "platform", "project", a build
 * configuration's or a target's name, "zx48 | debug"), and Reset takes it
 * back. Everything is done on a copy of the project: OK checks it (dist
 * inside the project) and the caller makes it the project
 * (IDEWorkspace::update) with the active entries as renamed or left
 * (activeNames()); Cancel leaves the project as it was. A new target
 * asks for its name, its platform and whose settings it copies.
 * Questions go through askNew(), askRename(), confirm() and tell(),
 * virtual so tests answer them.
 * Ownership: the caller owns the dialog; it owns its copy of the project.
 * Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_PROJECT_SETTINGS_DIALOG_H
#define IDE_WORKSPACE_PROJECT_SETTINGS_DIALOG_H

#include "ide/config/IDECodeStylePage.h"
#include "ide/config/IDEPlatformGlobals.h"
#include "ide/config/IDESettingsPage.h"
#include "ide/workspace/IDEProject.h"
#include "ide/workspace/IDEResourcePages.h"
#include "ide/workspace/IDEResourceTargetList.h"
#include "ui/widgets/UIComboBox.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UITabControl.h"
#include "ui/widgets/UITextInput.h"

/* What New... makes: a name, whose settings it copies (-1: none) and, a target's, its
 * platform. */
struct IDENewEntry {
    UIString name;
    int      from;
    UIString platform;

    IDENewEntry() : from(-1) {}
};

class IDEProjectSettingsDialog : public UIDialog {
public:
    enum Tab { TAB_GENERAL, TAB_BUILD, TAB_RUN, TAB_RESOURCES, TAB_CODE_STYLE, TAB_COUNT };

    /* Edits a copy of `project`, whose active entries are `active` (by IDEProjectList),
     * over the platforms' `globals` (NULL: none) and the IDE's editor settings `editor`
     * (NULL: the built-in defaults). */
    IDEProjectSettingsDialog(const IDEProject &project, const int active[IDE_LIST_COUNT],
                             IDEPlatformGlobals *globals, const IDEEditorLayers *editor);
    virtual ~IDEProjectSettingsDialog();

    IDEProject     &edited() { return _project; }
    /* The active entries' names, by IDEProjectList, after renames and removals. */
    const UIString *activeNames() const { return _active; }

    /* Shows tab `tab`. */
    void             showTab(Tab tab);
    /* For tests and the IDE. */
    UITabControl    *tabs() const { return _tabs; }
    UIComboBox      *selector(IDEProjectList list) const { return _selectors[list]; }
    /* The page of `category` shown: of the platform its tab shows. */
    IDESettingsPage *page(IDESettingCategory category) const;
    IDECodeStylePage *codeStylePage() const { return _codeStyle; }
    /* Resources: the Target list and kind `kind`'s pages. */
    IDEResourceTargetList *resourceTargets() const { return _resourceTargets; }
    IDEResourcePages *resourcePages(IDEResourceKind kind) const { return _kindPages[kind]; }
    /* Chooses, as the user would, item `index` of Resources' Target list. */
    void selectResources(int index);
    UITextInput     *nameField() const { return _name; }
    UITextInput     *mainField() const { return _main; }
    UITextInput     *sourcesField() const { return _sources; }
    UITextInput     *resourcesField() const { return _resources; }
    UITextInput     *distField() const { return _dist; }
    /* Chooses, as the user would, entry `index` of `list` (-1: All configurations, All
     * targets). */
    void             select(IDEProjectList list, int index);
    int              chosen(IDEProjectList list) const;
    /* The buttons' actions, as the user would, on the entry of `list` chosen. */
    void             addEntry(IDEProjectList list);
    void             renameEntry(IDEProjectList list);
    void             removeEntry(IDEProjectList list);

    virtual bool onNotify(const UINotification &n);

protected:
    /* Asks for a new entry of `list`. False if cancelled. */
    virtual bool askNew(IDEProjectList list, IDENewEntry *entry);
    /* Asks the new name of entry `current` of `list`. */
    virtual bool askRename(IDEProjectList list, const char *current, UIString *name);
    virtual bool confirm(const char *title, const char *text);
    virtual void tell(const char *title, const char *text);
    virtual bool canEnd(UICommandId result);

private:
    IDEProject              _project;
    IDEPlatformGlobals     *_globals;
    const IDEEditorLayers  *_editor;
    enum { LAYERED_TABS = TAB_RUN + 1 };   /* the tabs of the build's layers */
    IDEResolvedConfig       _inherited[LAYERED_TABS];   /* by Tab: what each tab's layer is
                                                           * over (the build's tabs) */
    UIString                _active[IDE_LIST_COUNT];
    UIString                _originNames[LAYERED_TABS][IDE_ORIGIN_COUNT];
    const char             *_origins[LAYERED_TABS][IDE_ORIGIN_COUNT];
    UIComboBox             *_selectors[IDE_LIST_COUNT];
    UIWidget               *_rename[IDE_LIST_COUNT], *_remove[IDE_LIST_COUNT];
    UITabControl           *_tabs;
    int                     _platforms;   /* IDEToolchains' */
    IDESettingsPage       **_pages;       /* by platform, then category */
    int                     _shown[IDE_BUILD_CATEGORY_COUNT];   /* the platform each shows */
    IDECodeStylePage       *_codeStyle;
    IDEResourceTargetList  *_resourceTargets;
    IDEResourcePages       *_kindPages[IDE_RESOURCE_KIND_COUNT];
    UITextInput            *_name, *_main, *_sources, *_resources, *_dist;

    IDESettingsPage *&pageOf(int platform, int category) const;
    UIWidget *makeGeneral();
    UIWidget *makeBuild();
    UIWidget *makeRun();
    UIWidget *makeResources();
    void      showResources();
    UIWidget *categoryHolder(IDESettingCategory category);
    void      addSelector(UIGrid *grid, IDEProjectList list);
    void      fillSelectors();
    void      showLayers();
    void      showPlatform(Tab tab, const char *platform);
    int       activeIndex(IDEProjectList list) const;
    int       platformIndex(const char *platform) const;
    void      generalChanged(const UIWidget *field);
};

#endif /* IDE_WORKSPACE_PROJECT_SETTINGS_DIALOG_H */
