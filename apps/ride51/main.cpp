/*
 * apps/ride51/main.cpp - RIDE51, the IDE (D-028): documents in tabs
 * (D-035), projects (D-055), building the project or the current file
 * with the Output and Problems panels (D-044), completion and navigation
 * (D-047), running and debugging in the emulators (D-050), installing
 * tools (D-054), and the File, Edit, Search, Project, Build, Run, Tools,
 * Window and Help menus of docs/ui-map.md.
 *
 * Usage: ride51 [--style retro|modern] [--theme ID] [file...]
 *        ride51 --version
 *   The files given are opened, each in a tab; a project's file
 *   (ride51.json) opens that project.
 */
#include "app/dirs.h"
#include "app/version.h"
#include "core/alloc.h"
#include "core/path.h"
#include "ide/build/IDEBuilder.h"
#include "ide/config/IDEPlatformSettingsDialog.h"
#include "ide/config/IDESettingsDialog.h"
#include "ide/debug/IDEDebugger.h"
#include "ide/editor/IDEDocuments.h"
#include "ide/editor/IDEFindInFiles.h"
#include "ide/editor/IDENavigator.h"
#include "ide/editor/IDEStructurePanel.h"
#include "ide/help/IDEHelp.h"
#include "ide/tools/IDECatalog.h"
#include "ide/tools/IDEPlatformsDialog.h"
#include "ide/workspace/IDEProjectManager.h"
#include "plat/fs.h"
#include "plat/process.h"
#include "ui/UIApplication.h"
#include "ui/widgets/UIMessageBox.h"
#include "ui/widgets/UIMenuBar.h"
#include "ui/widgets/UIStatusBar.h"
#include "ui/widgets/UIToolBar.h"

#include <stdio.h>
#include <string.h>

class Ride51 : public UIApplication {
public:
    Ride51()
        : UIApplication("ride51", "RIDE51"), _documents(NULL), _navigator(NULL), _tools(NULL),
          _globals(NULL), _workspace(NULL), _projects(NULL), _builder(NULL), _debugger(NULL),
          _finder(NULL), _structure(NULL), _help(NULL), _status(NULL)
    {
        setIcon("ride51");   /* a monitor (D-078) */
        setInitialSize(132, 44, true);   /* the first time, maximized: VS Code's, IntelliJ's */
    }
    virtual ~Ride51() { onStop(); }

protected:
    virtual bool onStart(int argc, char **argv)
    {
        int i;
        _catalog.loadProgram();   /* before anything asks for the settings or the tools */
        IDECatalog::setInstance(&_catalog);
        root()->setDocumentMode(UI_DOCUMENTS_TABS);
        _documents = new IDEDocuments(documentTabs(), commands(), dock());
        _navigator = new IDENavigator(_documents, commands(), dock());
        _tools = createTools();
        _globals = createGlobals();
        _workspace = new IDEWorkspace(_globals);
        _workspace->setEditorSettings(&_editor);
        _documents->setSettingsSource(_workspace);
        _documents->setIdeSettings(&_editor);
        _navigator->setWorkspace(_workspace);
        _projects = new IDEProjectManager(_workspace, _documents, dock(), commands());
        _finder = new IDEFindInFiles(_documents, _workspace, dock(), commands());
        _structure = new IDEStructurePanel(_documents, _navigator);
        dock()->addPanel(_structure);
        _builder = new IDEBuilder(_documents, _workspace, dock(), commands(), loop(), *_tools);
        _projects->panel()->setResourcePreviewer(_builder);
        _debugger = new IDEDebugger(_documents, _builder, dock(), commands(), loop());
        _debugger->setApplication(this);
        _help = new IDEHelp(_documents, *_tools, commands(), dock());
        {   /* the loose files' state (breakpoints, watches, recent files): config/ride51/
             * (D-029, D-081), read once every part of it is there */
            CoreStrBuf state;
            core_strbuf_init(&state);
            app_dir(APP_DIR_CONFIG, name(), &state, NULL);
            core_path_append(&state, CORE_STR_LIT("workspace.json"));
            _workspace->setLooseStateFile(core_strbuf_cstr(&state));
            core_strbuf_clear(&state);   /* the recent projects: config/ride51/projects.json */
            app_dir(APP_DIR_CONFIG, name(), &state, NULL);
            core_path_append(&state, CORE_STR_LIT("projects.json"));
            _projects->setRecentFile(core_strbuf_cstr(&state));
            core_strbuf_clear(&state);   /* the trusted ones (D-114): config/ride51/trusted.json */
            app_dir(APP_DIR_CONFIG, name(), &state, NULL);
            core_path_append(&state, CORE_STR_LIT("trusted.json"));
            _projects->trustedProjects().setFile(core_strbuf_cstr(&state));
            core_strbuf_clear(&state);   /* and RIDE51's own examples */
            if (app_dir(APP_DIR_EXAMPLES, NULL, &state, NULL) == CORE_STATUS_OK) {
                _projects->trustedProjects().setExamples(core_strbuf_cstr(&state));
            }
            core_strbuf_fini(&state);
        }
        addCommands();
        buildMenus();
        for (i = 1; i < argc; i++) {
            if (!option(argv, argc, &i)) {
                openArgument(argv[i]);
            }
        }
        return true;
    }

    virtual void onStop()
    {
        delete _help;   /* the dock destroys its panel */
        _help = NULL;
        if (_structure != NULL) {
            _structure->detach();   /* the dock destroys it, after the documents are gone */
            _structure = NULL;
        }
        delete _debugger;
        _debugger = NULL;
        delete _builder;
        delete _finder;
        _finder = NULL;
        delete _projects;
        _projects = NULL;
        if (_navigator != NULL) {
            _navigator->setWorkspace(NULL);   /* its recent files leave the workspace */
        }
        delete _workspace;
        delete _globals;
        delete _tools;
        delete _navigator;
        delete _documents;
        _builder = NULL;
        _workspace = NULL;
        _globals = NULL;
        _tools = NULL;
        _navigator = NULL;
        _documents = NULL;
    }

    /* Closing the window asks about unsaved changes, as File > Exit does. */
    virtual void onCloseRequest() { exitIde(); }
    /* Back from another program: the files changed outside (IntelliJ's synchronization). */
    virtual void onFocusIn()
    {
        if (_documents != NULL) {
            _documents->checkFiles();
        }
    }

private:
    IDECatalog    _catalog;   /* the tools, toolchains and libraries (D-097): kept to the end */
    IDEDocuments *_documents;
    IDENavigator *_navigator;
    IDETools     *_tools;
    IDEPlatformGlobals *_globals;
    IDEWorkspace *_workspace;
    IDEProjectManager *_projects;
    IDEBuilder   *_builder;
    IDEDebugger  *_debugger;
    IDEFindInFiles *_finder;
    IDEStructurePanel *_structure;
    IDEHelp      *_help;
    UIStatusBar  *_status;
    IDEKeymap     _keymap;
    IDEEditorLayers _editor;   /* the IDE's editor settings (04 §2) */

    /* settings.json: the keymap (D-072) and the editor's settings beside the ui's members. */
    virtual void readSettings(const CoreJsonValue *doc)
    {
        CoreStrBuf file;
        _keymap.read(core_json_object_get(doc, "keymap"));
        _keymap.apply(commands());
        core_strbuf_init(&file);
        settingsPath(&file);
        _editor.read(core_json_object_get(doc, "editor"), core_strbuf_cstr(&file));
        core_strbuf_fini(&file);
        _documents->applySettings();
    }

    virtual void writeSettings(CoreJsonWriter *w)
    {
        core_json_write_key(w, CORE_STR_LIT("keymap"));
        _keymap.write(w);
        core_json_write_key(w, CORE_STR_LIT("editor"));
        _editor.write(w);
    }

    /* Tools ▸ Platform settings: each platform's own, what its projects inherit (D-072). */
    void openPlatformSettings()
    {
        IDEPlatformSettingsDialog dialog(_globals, _workspace->platform());
        if (dialog.exec(dock()) == UI_COMMAND_OK) {
            _workspace->changed(IDE_WORKSPACE_CONTENTS);   /* the project may build otherwise */
        }
    }

    /* Run ▸ Edit configurations (IntelliJ's): how the program runs, the emulator's machine
     * and screen: the project's Run settings. */
    void editRunConfigurations() { _projects->openSettings(IDEProjectSettingsDialog::TAB_RUN); }
    bool hasProject() { return _workspace->project() != NULL; }

    /* File ▸ Settings (IntelliJ's): appearance (and the modern style's font), keymap, the
     * editor and its code style. */
    void openSettings()
    {
        IDEKeymap         before = _keymap;
        IDEEditorLayers   editor;
        editor.assign(_editor);
        IDESettingsDialog dialog(&commands(), &_keymap, &_editor, themes(), appearance(),
                                 fontFamilies());
        if (dialog.exec(dock()) != UI_COMMAND_OK) {
            _keymap = before;
            _keymap.apply(commands());
            _editor.assign(editor);
            return;
        }
        setAppearance(dialog.appearance());
        _documents->applySettings();
    }

    /* The tools, configured in config/ride51/tools.json and installed in
     * <program dir>/tools (D-029, D-042). */
    IDETools *createTools()
    {
        CoreStrBuf config, installed;
        IDETools  *tools;
        core_strbuf_init(&config);
        core_strbuf_init(&installed);
        app_dir(APP_DIR_CONFIG, name(), &config, NULL);
        core_path_append(&config, CORE_STR_LIT("tools.json"));
        app_dir(APP_DIR_TOOLS, name(), &installed, NULL);
        tools = new IDETools(core_strbuf_cstr(&config), core_strbuf_cstr(&installed));
        tools->load(NULL);   /* a problem is told when building */
        core_strbuf_fini(&config);
        core_strbuf_fini(&installed);
        return tools;
    }

    /* Each platform's global settings: config/ride51/platforms/ (D-029). */
    IDEPlatformGlobals *createGlobals()
    {
        CoreStrBuf config;
        IDEPlatformGlobals *globals;
        core_strbuf_init(&config);
        app_dir(APP_DIR_CONFIG, name(), &config, NULL);
        globals = new IDEPlatformGlobals(core_strbuf_cstr(&config));
        core_strbuf_fini(&config);
        return globals;
    }

    /* A file of the command line: a project's opens the project. */
    void openArgument(const char *path)
    {
        CoreStr    name = core_path_filename(core_str_from_cstr(path));
        CoreStrBuf full;
        if (name.len != strlen(IDEProject::FILE_NAME) ||
            strncmp(name.ptr, IDEProject::FILE_NAME, name.len) != 0) {
            _documents->open(path);
            return;
        }
        core_strbuf_init(&full);
        if (plat_path_real(path, &full, NULL) == CORE_STATUS_OK) {
            _projects->openProject(core_strbuf_cstr(&full));
        } else {
            _projects->openProject(path);   /* tells why it cannot */
        }
        core_strbuf_fini(&full);
    }

    /* --style and --theme; true if argv[*i] was one (and its value). */
    bool option(char **argv, int argc, int *i)
    {
        bool style = strcmp(argv[*i], "--style") == 0;
        bool theme = strcmp(argv[*i], "--theme") == 0;
        if (!(style || theme) || *i + 1 >= argc) {
            return false;
        }
        ++*i;
        if (style) {
            setStyle(strcmp(argv[*i], "modern") == 0 ? UI_STYLE_MODERN : UI_STYLE_RETRO);
        } else if (!setTheme(argv[*i])) {
            fprintf(stderr, "unknown theme %s\n", argv[*i]);
        }
        return true;
    }

    void addCommands()
    {
        const PlatKey f10 = PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_F10);
        addCommand("app.exit", "E&xit", UIShortcut('x', PLAT_MOD_ALT), UI_ACTION(Ride51, exitIde));
        addCommand("menu.activate", "&Menu", UIShortcut(f10, 0), UI_ACTION(Ride51, activateMenu));
        addCommand("app.settings", "Se&ttings...", UIShortcut('s', PLAT_MOD_CTRL | PLAT_MOD_ALT),
                   UI_ACTION(Ride51, openSettings));
        addCommand("tools.platformSettings", "Platform &settings...", UIShortcut(),
                   UI_ACTION(Ride51, openPlatformSettings));
        addCommand("run.editConfigurations", "Edit con&figurations...", UIShortcut(),
                   UI_ACTION(Ride51, editRunConfigurations), UI_CONDITION(Ride51, hasProject));
        addCommand("tools.platforms", "&Platforms and tools...", UIShortcut(),
                   UI_ACTION(Ride51, openPlatforms));
        addCommand("help.about", "&About RIDE51", UIShortcut(), UI_ACTION(Ride51, about));
        commands().setIcon("file.new", UI_ICON_NEW);
        commands().setIcon("file.open", UI_ICON_OPEN);
        commands().setIcon("file.save", UI_ICON_SAVE);
        commands().setIcon("search.find", UI_ICON_FIND);
    }

    void buildMenus()
    {
        UIMenuBar   *bar = new UIMenuBar(&commands());
        UIMenu      *file = new UIMenu("&File");
        UIMenu      *properties = new UIMenu("File &properties");
        UIMenu      *eol = new UIMenu("&Line endings");
        UIMenu      *edit = new UIMenu("&Edit");
        UIMenu      *search = new UIMenu("&Search");
        UIMenu      *project = _projects->createMenu("&Project");
        UIMenu      *build = new UIMenu("&Build");
        UIMenu      *run = _debugger->createMenu("&Run");
        run->addCommand("run.editConfigurations");   /* (the application's) */
        UIMenu      *toolsMenu = new UIMenu("&Tools");
        UIMenu      *window = dock()->createDockMenu("&Window");
        UIMenu      *help = new UIMenu("&Help");
        UIStatusBar *status = new UIStatusBar(&commands());
        UIToolBar   *tools = new UIToolBar(&commands());

        file->addCommand("project.new");   /* the projects first, then the files (the user's) */
        file->addCommand("project.open");
        file->addSubmenu(_projects->createRecentMenu("Recent pro&jects"));
        file->addCommand("project.close");
        file->addSeparator();
        file->addCommand("file.new");
        file->addCommand("file.open");
        file->addSeparator();
        file->addCommand("file.save");
        file->addCommand("file.saveAs");
        file->addCommand("file.saveAll");
        file->addCommand("file.reloadAll");
        file->addSeparator();
        eol->addCommand("file.eol.lf");
        eol->addCommand("file.eol.crlf");
        eol->addCommand("file.eol.cr");
        properties->addCommand("file.encoding");
        properties->addSubmenu(eol);
        properties->addSubmenu(_documents->createLanguageMenu("Lan&guage"));
        file->addSubmenu(properties);
        file->addSeparator();
        file->addCommand("app.settings");
        file->addSeparator();
        file->addCommand(UI_COMMAND_DOCUMENT_CLOSE);
        file->addCommand("app.exit");
        edit->addCommand(UI_COMMAND_UNDO);
        edit->addCommand(UI_COMMAND_REDO);
        edit->addSeparator();
        edit->addCommand(UI_COMMAND_CUT);
        edit->addCommand(UI_COMMAND_COPY);
        edit->addCommand(UI_COMMAND_PASTE);
        edit->addSeparator();
        edit->addCommand(UI_COMMAND_SELECT_ALL);
        edit->addCommand(UI_COMMAND_EXTEND_SELECTION);
        edit->addCommand(UI_COMMAND_SHRINK_SELECTION);
        edit->addSeparator();
        edit->addCommand(UI_COMMAND_DUPLICATE);
        edit->addCommand(UI_COMMAND_DELETE_LINE);
        edit->addCommand(UI_COMMAND_MOVE_LINE_UP);
        edit->addCommand(UI_COMMAND_MOVE_LINE_DOWN);
        {   /* IntelliJ's Edit ▸ Caret: the carets */
            UIMenu *carets = new UIMenu("C&arets");
            carets->addCommand(UI_COMMAND_CARET_ABOVE);
            carets->addCommand(UI_COMMAND_CARET_BELOW);
            carets->addCommand(UI_COMMAND_NEXT_OCCURRENCE);
            carets->addCommand(UI_COMMAND_ALL_OCCURRENCES);
            edit->addSubmenu(carets);
        }
        edit->addSeparator();
        edit->addCommand(UI_COMMAND_COMPLETE);
        edit->addCommand(UI_COMMAND_DOCUMENTATION);
        {   /* IntelliJ's Code ▸ Folding */
            UIMenu *folding = new UIMenu("&Folding");
            folding->addCommand(UI_COMMAND_EXPAND_REGION);
            folding->addCommand(UI_COMMAND_COLLAPSE_REGION);
            folding->addCommand(UI_COMMAND_EXPAND_ALL_REGIONS);
            folding->addCommand(UI_COMMAND_COLLAPSE_ALL_REGIONS);
            edit->addSubmenu(folding);
        }
        search->addCommand("search.find");
        search->addCommand("search.replace");
        search->addCommand("search.findNext");
        search->addCommand("search.findPrevious");
        search->addSeparator();
        search->addCommand("search.findInFiles");
        search->addCommand("search.replaceInFiles");
        search->addSeparator();
        search->addCommand("search.goToLine");
        search->addCommand("search.declaration");
        search->addCommand("search.file");
        search->addCommand("search.recentFiles");
        search->addCommand("search.symbol");
        search->addCommand("search.fileStructure");
        search->addCommand("project.selectIn");
        search->addCommand("file.openFolder");
        search->addSeparator();
        search->addCommand("search.back");
        search->addCommand("search.forward");
        build->addCommand("build.build");
        build->addCommand("build.rebuild");
        build->addCommand("build.clean");
        build->addCommand("build.buildAllTargets");
        build->addCommand("build.cancel");
        build->addSeparator();
        build->addCommand("build.nextProblem");
        build->addCommand("build.previousProblem");
        toolsMenu->addCommand("tools.platforms");
        toolsMenu->addCommand("tools.platformSettings");
        window->addSeparator();
        window->addCommand("ui.toolBar");
        window->addSeparator();
        window->addCommand(UI_COMMAND_DOCUMENT_NEXT);
        window->addCommand(UI_COMMAND_DOCUMENT_PREVIOUS);
        help->addCommand("help.contents");
        help->addCommand("help.index");
        help->addCommand("help.topicSearch");
        help->addCommand("help.previousTopic");
        help->addSeparator();
        help->addCommand("help.about");
        bar->addMenu(file);
        bar->addMenu(edit);
        bar->addMenu(search);
        bar->addMenu(project);
        bar->addMenu(build);
        bar->addMenu(run);
        bar->addMenu(toolsMenu);
        bar->addMenu(window);
        bar->addMenu(help);
        bar->setActivateCommand("menu.activate");
        root()->setMenuBar(bar);

        tools->addCommand("file.new", "New");
        tools->addCommand("file.open", "Open");
        tools->addCommand("file.save", "Save");
        tools->addSeparator();
        tools->addCommand(UI_COMMAND_UNDO, "Undo");
        tools->addCommand(UI_COMMAND_REDO, "Redo");
        tools->addSeparator();
        tools->addCommand(UI_COMMAND_CUT, "Cut");
        tools->addCommand(UI_COMMAND_COPY, "Copy");
        tools->addCommand(UI_COMMAND_PASTE, "Paste");
        tools->addSeparator();
        tools->addCommand("search.find", "Find");
        tools->addSeparator();
        tools->addCommand("build.build", "Build");   /* Cancel build in its place while it builds */
        tools->addAlternative("build.cancel");
        tools->addSeparator();
        tools->addWidget(_projects->createRunList());   /* IntelliJ's run configurations */
        tools->addCommand("run.run", "Run");   /* IntelliJ's: Rerun's icon while it runs */
        tools->addCommand("run.debug", "Debug");   /* Pause while it runs, Resume when stopped */
        tools->addAlternative("run.pause");
        tools->addAlternative("run.resume", _debugger);
        tools->addCommand("run.stop", "Stop");
        setToolBar(tools);

        status->addCommand("menu.activate");
        status->addCommand("app.exit");
        root()->setStatusBar(status);
        _status = status;
    }

    void exitIde()
    {
        if (_documents->closeAll()) {
            quit();
        }
    }

    void activateMenu() { root()->menuBar()->activate(); }

    void openPlatforms()
    {
        IDEPlatformsDialog dialog(_tools, loop());
        dialog.exec(dock());
    }

    /* Help ▸ About RIDE51: the product and its version (D-074). */
    void about()
    {
        CoreStrBuf text;
        core_strbuf_init(&text);
        core_strbuf_append_cstr(&text, APP_PRODUCT_NAME " ");
        core_strbuf_append_cstr(&text, app_version(APP_PROGRAM_RIDE51));
        core_strbuf_append_cstr(&text, "\nA modern retro IDE.\n\nCopyright (c) 2026 area51bis. "
                                       "MIT License.");
        messageBox("About RIDE51", core_strbuf_cstr(&text), UI_MESSAGE_OK);
        core_strbuf_fini(&text);
    }
};

static void reportLeak(const char *file, int line, size_t size, void *user)
{
    CORE_UNUSED(user);
    fprintf(stderr, "leak: %lu bytes at %s:%d\n", (unsigned long)size, file, line);
}

int main(int argc, char **argv)
{
    int rc;
    plat_stdio_utf8();
    if (app_version_requested(APP_PROGRAM_RIDE51, argc, argv)) {
        return 0;
    }
    {
        Ride51 ide;
        rc = ide.run(argc, argv);
    }
    if (core_alloc_report_leaks(reportLeak, NULL) != 0) {
        return 1;
    }
    return rc;
}
