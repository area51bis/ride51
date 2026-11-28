/*
 * ide/workspace/IDEProjectSettingsDialog.h - Project settings (D-055,
 * reorganized by D-072; Project ▸ Project settings...), a tab for each
 * thing a setting can belong to:
 *   - General: what the project is, the same for all its configurations:
 *     its name, platform, main, sources, resources and dist, and its
 *     tools (the toolchain, the assembler: the Tools category);
 *   - Build: "Configuration: [All configurations | debug (active) | ...]"
 *     with New..., Rename..., Remove, as Visual Studio's property pages;
 *     below, a page each of Build, Platform and Tool options, for the
 *     configuration chosen ("All configurations": the project's own
 *     settings, which every configuration inherits);
 *   - Run: "Run configuration: [Default (active) | ...]" with New...,
 *     Rename..., Remove; below, how the program runs (run.*: the
 *     arguments, the screen, the machine the emulator gives it), over the
 *     active build configuration;
 *   - Code Style: the project's code style (IDECodeStylePage), of every
 *     language or of one, over the IDE's (Settings ▸ Code Style).
 *
 *   ┌General┬Build┬Run┬Code Style┐
 *   │ Configuration: [debug (active)     v]  New...  Rename...  Remove
 *   │ ┌Build┬Platform┬Tool options┐
 *   │ │ Optimization      [None (best for debu v]  project        Reset
 *   │ ...
 *   What the setting chosen does, or why its value is not valid
 *                                                         [ OK ] [Cancel]
 *
 * Each value shows whether it is set in that layer or inherited, and from
 * where ("default", "platform", "project", the active build
 * configuration for a run configuration's), and Reset takes it back.
 * Everything is done on a copy of the project: OK checks it (dist inside
 * the project) and the caller makes it the project (IDEWorkspace::update)
 * with the active configurations as renamed or left (activeConfig(),
 * activeRun()); Cancel leaves the project as it was.
 * Questions go through askNew(), askRename(), confirm() and tell(),
 * virtual so tests answer them.
 * Ownership: the caller owns the dialog; it owns its copy of the project.
 * Thread-safety: UI thread only.
 */
#ifndef IDE_WORKSPACE_PROJECT_SETTINGS_DIALOG_H
#define IDE_WORKSPACE_PROJECT_SETTINGS_DIALOG_H

#include "ide/config/IDECodeStylePage.h"
#include "ide/config/IDESettingsPage.h"
#include "ide/workspace/IDEProject.h"
#include "ui/widgets/UIComboBox.h"
#include "ui/widgets/UIDialog.h"
#include "ui/widgets/UIStaticText.h"
#include "ui/widgets/UITabControl.h"
#include "ui/widgets/UITextInput.h"

class IDEProjectSettingsDialog : public UIDialog, private IDESettingsPageListener {
public:
    enum Tab { TAB_GENERAL, TAB_BUILD, TAB_RUN, TAB_CODE_STYLE, TAB_COUNT };

    /* Edits a copy of `project`, whose active configurations are `config`
     * and `run`, over its platform's `globals` (NULL: none) and the IDE's
     * editor settings `editor` (NULL: the built-in defaults). */
    IDEProjectSettingsDialog(const IDEProject &project, int config, int run,
                             const IDESettingsLayer *globals, const IDEEditorLayers *editor);
    virtual ~IDEProjectSettingsDialog();

    IDEProject     &edited() { return _project; }
    /* The active configurations' names, after renames and removals. */
    const UIString &activeConfig() const { return _activeConfig; }
    const UIString &activeRun() const { return _activeRun; }

    /* Shows tab `tab` (its notes below). */
    void             showTab(Tab tab);
    /* For tests and the IDE. */
    UITabControl    *tabs() const { return _tabs; }
    UIComboBox      *configSelector() const { return _configs; }
    UIComboBox      *runSelector() const { return _runs; }
    IDESettingsPage *page(IDESettingCategory category) const { return _pages[category]; }
    IDECodeStylePage *codeStylePage() const { return _codeStyle; }
    UITextInput     *nameField() const { return _name; }
    UITextInput     *mainField() const { return _main; }
    UITextInput     *sourcesField() const { return _sources; }
    UITextInput     *resourcesField() const { return _resources; }
    UITextInput     *distField() const { return _dist; }
    const UIString  &description() const { return _description->text(); }
    /* Chooses, as the user would, the build configuration `index` (-1: All configurations)
     * or the run configuration `index`. */
    void             selectConfig(int index);
    void             selectRun(int index);
    int              chosenConfig() const { return _configs->selected() - 1; }
    int              chosenRun() const { return _runs->selected(); }
    /* The buttons' actions, as the user would: on the build configurations, or the run
     * ones (`run`). */
    void             addConfiguration(bool run);
    void             renameConfiguration(bool run);
    void             removeConfiguration(bool run);

    virtual bool onNotify(const UINotification &n);

protected:
    /* Asks the name of a new configuration (a run configuration's if `run`) and which of
     * that kind to copy (-1: none). False if cancelled. */
    virtual bool askNew(bool run, UIString *name, int *copyFrom);
    /* Asks the new name of `current` (a run configuration's if `run`). */
    virtual bool askRename(const char *current, bool run, UIString *name);
    virtual bool confirm(const char *title, const char *text);
    virtual void tell(const char *title, const char *text);
    virtual bool canEnd(UICommandId result);

private:
    IDEProject              _project;
    const IDESettingsLayer *_globals;
    const IDEEditorLayers  *_editor;
    IDEResolvedConfig       _inherited[TAB_CODE_STYLE];   /* by Tab: what each tab's layer is
                                                           * over (the build's tabs) */
    UIString                _activeConfig, _activeRun;
    UIString                _originNames[IDE_ORIGIN_COUNT];
    const char             *_origins[IDE_ORIGIN_COUNT];
    UIComboBox             *_configs;
    UIComboBox             *_runs;
    UIWidget               *_renameConfig, *_removeConfig, *_renameRun, *_removeRun;
    UITabControl           *_tabs;
    IDESettingsPage        *_pages[IDE_BUILD_CATEGORY_COUNT];
    IDECodeStylePage       *_codeStyle;
    UITextInput            *_name, *_main, *_sources, *_resources, *_dist;
    UIStaticText           *_description;

    UIWidget *makeGeneral();
    UIWidget *makeBuild();
    UIWidget *makeRun();
    UIWidget *selectorRow(const char *label, UIComboBox *box, bool run);
    void      fillSelectors();
    void      showLayers();
    int       activeConfigIndex() const;
    void      generalChanged(const UIWidget *field);

    virtual void settingFocused(IDESettingsPage &page, const IDESettingInfo &info,
                                const char *problem);
};

#endif /* IDE_WORKSPACE_PROJECT_SETTINGS_DIALOG_H */
