/*
 * emu/window/EmuWindow.cpp - An emulator standalone (see EmuWindow.h).
 */
#include "emu/window/EmuWindow.h"

#include "emu/window/EmuInputDialog.h"

#include "core/path.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIMenuBar.h"
#include "ui/widgets/UIMessageBox.h"
#include "ui/widgets/UIPickDialog.h"
#include "ui/widgets/UIStatusBar.h"

#include "plat/time.h"

#include <stdio.h>
#include <string.h>

/* Host time a turn at full speed runs the machine for. */
#define FAST_TURN_NS 20000000u

/* A turn while the machine runs (half a frame); while the debugger has it
 * stopped, the wait for its requests. */
static const int STOPPED_WAIT_MS = 5;

EmuWindow::EmuWindow(const char *program, const EmuOptions *options, EmuSound *sound,
                     EmuAudio **audio, uint64_t hz, uint64_t frame, bool hasMouse)
    : UIApplication(program, program), _program(program), _o(options), _sound(sound),
      _audio(audio), _server(NULL), _input(NULL), _view(NULL), _hasMouse(hasMouse), _paused(false),
      _held(false), _unlimited(options->unlimited), _shot(false), _openable(NULL), _shader(-1),
      _screens(new Screen[SCREENS_MAX]), _screenCount(0), _screen(0), _systemSetting(-1),
      _monitorDialog(NULL)
{
    core_array_init(&_files, sizeof(FileBinding));
    memset(_shaders, 0, sizeof _shaders);
    emu_pace_init(&_pace, hz, frame, 0);
    setIcon(program);   /* data/icons/apps/<program>.ico: a cassette, a floppy disk (D-078) */
    setGpu(true);       /* the machine's picture scaled by the GPU where there is one (D-135) */
    if (options->style != NULL && strcmp(options->style, "modern") == 0) {
        setStyle(UI_STYLE_MODERN);
    }
}

EmuWindow::~EmuWindow()
{
    closeMonitorDialog();
    delete[] _screens;
    core_array_fini(&_files);
}

bool EmuWindow::commandChecked(UICommandId id)
{
    if (id == UICommandId("machine.capture")) {
        return inputCaptor() != NULL;
    }
    if (id == UICommandId("machine.pause")) {
        return _paused;
    }
    if (id == UICommandId("options.sound")) {
        return *_audio != NULL;
    }
    if (id == UICommandId("options.fullSpeed")) {
        return _unlimited;
    }
    int index, value;
    if (settingOf(id, &index, &value)) {
        return value < 0 ? valueOf(index) != 0 : valueOf(index) == value;
    }
    return UIApplication::commandChecked(id);
}

bool EmuWindow::commandEnabled(UICommandId id)
{
    int index, value;
    const FileBinding *f = fileBinding(id);
    if (settingOf(id, &index, &value)) {
        return enabledOf(index, value);
    }
    if (f != NULL) {
        return f->enabled == NULL || (this->*f->enabled)();
    }
    return UIApplication::commandEnabled(id);
}

void EmuWindow::commandExecute(UICommandId id)
{
    int index, value;
    const FileBinding *f = fileBinding(id);
    if (f != NULL) {
        runFile(*f);
    } else if (!settingOf(id, &index, &value)) {
        UIApplication::commandExecute(id);
    } else if (value < 0) {
        choose(index, !valueOf(index));
    } else if (value != valueOf(index)) {
        choose(index, value);
    }
}

/* ---- Settings (D-135) ------------------------------------------------------- */

int EmuWindow::valueOf(int index)
{
    return _o->ui->settings[index].common ? _o->ui->values[index] : settingValue(index);
}

void EmuWindow::choose(int index, int value)
{
    if (_o->ui->settings[index].common) {
        _o->ui->values[index] = value;
        _screens[_screen].values[index] = value;
        if (index == commonIndex("monitorType")) {   /* its shader and parameters */
            presetScreen(&_screens[_screen]);
            takeScreen(_screen);
        }
        applyScreen();
    } else {
        settingChoose(index, value);
        followSystem();   /* another system's, if another machine */
    }
}

/* The window's: drawn by the GPU. */
bool EmuWindow::enabledOf(int index, int value)
{
    if (!_o->ui->settings[index].common) {
        return value < 0 ? settingEnabled(index) : settingValueEnabled(index, value);
    }
    return hasGpu();
}

const char *EmuWindow::settingNow(const char *id)
{
    int index = commonIndex(id);
    return settingValueId(index, valueOf(index));
}

int EmuWindow::settingValue(int index)
{
    return _o->ui->values[index];
}

void EmuWindow::settingChoose(int index, int value)
{
    _o->ui->values[index] = value;
}

bool EmuWindow::settingEnabled(int index)
{
    return !_o->ui->settings[index].restarts || notDebugging();
}

const char *EmuWindow::fileName(const char *id, const char *described)
{
    CORE_UNUSED(id);
    return described;
}

const char *EmuWindow::settingValueId(int index, int value) const
{
    const EmuSetting *s = &_o->ui->settings[index];
    return value >= 0 && value < s->count ? s->choices[value].id : NULL;
}

int EmuWindow::settingValueOf(int index, const char *valueId) const
{
    return emu_setting_value_index(&_o->ui->settings[index], valueId);
}

bool EmuWindow::settingValueEnabled(int index, int value)
{
    CORE_UNUSED(value);
    return settingEnabled(index);
}

bool EmuWindow::isSetting(int index, const char *id) const
{
    return strcmp(_o->ui->settings[index].id, id) == 0;
}

bool EmuWindow::settingOf(UICommandId id, int *index, int *value) const
{
    const char *text = id.text(), *dot;
    if (strncmp(text, "setting.", 8) != 0) {
        return false;
    }
    text += 8;
    dot = strchr(text, '.');
    *index = emu_ui_setting(_o->ui, text, dot ? (size_t)(dot - text) : strlen(text));
    if (*index < 0) {
        return false;
    }
    *value = dot ? emu_setting_value_index(&_o->ui->settings[*index], dot + 1) : -1;
    return dot == NULL || *value >= 0;
}

/* ---- The description's commands and menus (D-135) ---------------------------- */

static const char *jsonText(const CoreJsonValue *v)
{
    return v != NULL && v->type == CORE_JSON_STRING ? v->as.string.ptr : NULL;
}

static const CoreJsonValue *jsonGet(const CoreJsonValue *o, const char *key)
{
    return o != NULL && o->type == CORE_JSON_OBJECT ? core_json_object_get(o, key) : NULL;
}

void EmuWindow::uiError(const char *what, const char *id)
{
    if (_uiError.empty()) {
        CoreStrBuf m;
        core_strbuf_init(&m);
        core_strbuf_append_fmt(&m, "%s: %s %s", _o->ui->name, what, id);
        _uiError.set(core_strbuf_cstr(&m));
        core_strbuf_fini(&m);
    }
}

bool EmuWindow::describedCommand(const char *id, UIString *outLabel, UIShortcut *outShortcut)
{
    const CoreJsonValue *d = emu_ui_command(_o->ui, id);
    const char *keys = jsonText(jsonGet(d, "shortcut"));
    const char *label = jsonText(d) != NULL ? jsonText(d) : jsonText(jsonGet(d, "label"));
    *outShortcut = UIShortcut();
    if (label == NULL) {
        uiError("no description of the command", id);
        return false;
    }
    outLabel->set(label);
    if (keys != NULL && !UICommandTable::parseShortcut(keys, outShortcut)) {
        uiError("a shortcut that names no key:", keys);
    }
    return true;
}

void EmuWindow::bind(const char *id, Action action, Condition enabled)
{
    UIString text;
    UIShortcut keys;
    if (describedCommand(id, &text, &keys)) {
        addCommand(id, text.cStr(), keys, action, enabled);
    }
}

void EmuWindow::bindFile(const char *id, FileAction action, Condition enabled)
{
    UIString text;
    UIShortcut keys;
    FileBinding f;
    if (!describedCommand(id, &text, &keys)) {
        return;
    }
    if (jsonGet(emu_ui_command(_o->ui, id), "file") == NULL) {
        uiError("no \"file\" for the command", id);
        return;
    }
    f.id = commands().add(id, text.cStr(), keys, this);
    f.action = action;
    f.enabled = enabled;
    core_array_append(&_files, &f);
}

void EmuWindow::bindCommands()
{
}

const EmuWindow::FileBinding *EmuWindow::fileBinding(UICommandId id) const
{
    size_t i;
    for (i = 0; i < _files.count; i++) {
        const FileBinding *f = CORE_ARRAY_AT(&_files, FileBinding, i);
        if (id == f->id) {
            return f;
        }
    }
    return NULL;
}

/* The description's "file": the dialog (open or save, its title, filters and name), a ZIP
 * archive's file picked (with "zip"), then the emulator's code with the path. */
void EmuWindow::runFile(const FileBinding &f)
{
    const CoreJsonValue *d = jsonGet(emu_ui_command(_o->ui, f.id.text()), "file");
    const CoreJsonValue *filters = jsonGet(d, "filters"), *zip = jsonGet(d, "zip");
    const char *title = jsonText(jsonGet(d, "title")), *name = jsonText(jsonGet(d, "name"));
    bool save = jsonText(jsonGet(d, "mode")) != NULL &&
                strcmp(jsonText(jsonGet(d, "mode")), "save") == 0;
    UIFileDialog dialog(save ? UIFileDialog::MODE_SAVE : UIFileDialog::MODE_OPEN,
                        title != NULL ? title : "");
    UIString path, entry;
    bool ok, inZip;
    size_t i;
    for (i = 0; filters != NULL && filters->type == CORE_JSON_ARRAY && i < filters->as.array.count;
         i++) {
        const CoreJsonValue *pair = filters->as.array.items[i];
        if (pair->type == CORE_JSON_ARRAY && pair->as.array.count == 2) {
            dialog.addFilter(jsonText(pair->as.array.items[0]),
                             jsonText(pair->as.array.items[1]));
        }
    }
    if ((name = fileName(f.id.text(), name)) != NULL) {
        dialog.setFileName(name);
    }
    hold(true);
    ok = dialog.exec(root()) == UI_COMMAND_OK;
    hold(false);
    if (!ok) {
        return;
    }
    path = dialog.path();
    inZip = !save && zip != NULL && zip->type == CORE_JSON_BOOL && zip->as.boolean &&
            core_path_match(CORE_STR_LIT("*.zip"), core_str_from_cstr(path.cStr()), true);
    if (inZip && !pickInArchive(title != NULL ? title : "", path.cStr(), _openable, &entry)) {
        return;
    }
    (this->*f.action)(path.cStr(), inZip ? entry.cStr() : NULL);
}

void EmuWindow::addSetting(UIMenu *into, const char *id, bool inlined)
{
    int index = emu_ui_setting(_o->ui, id, strlen(id)), k;
    CoreStrBuf name;
    if (index < 0) {
        uiError("a menu's item of no setting:", id);
        return;
    }
    const EmuSetting *s = &_o->ui->settings[index];
    core_strbuf_init(&name);
    core_strbuf_append_fmt(&name, "setting.%s", s->id);
    if (s->choices == NULL) {
        into->addCommand(commands().add(core_strbuf_cstr(&name), s->label, UIShortcut(), this));
    } else {
        UIMenu *sub = inlined ? into : new UIMenu(s->label);
        size_t base = name.len;
        for (k = 0; k < s->count; k++) {
            core_strbuf_truncate(&name, base);
            core_strbuf_append_fmt(&name, ".%s", s->choices[k].id);
            sub->addCommand(commands().add(core_strbuf_cstr(&name), s->choices[k].label,
                                           UIShortcut(), this));
        }
        if (!inlined) {
            into->addSubmenu(sub);
        }
    }
    core_strbuf_fini(&name);
}

/* One of the application's submenus by its name ("style"), or NULL. */
UIMenu *EmuWindow::applicationMenu(const char *name, const char *label)
{
    static const struct {
        const char *name;
        UIMenu *(UIApplication::*make)(const char *label);
    } MENUS[] = {
        { "style", &UIApplication::createStyleMenu },
        { "theme", &UIApplication::createThemeMenu },
        { "zoom", &UIApplication::createZoomMenu },
        { "font", &UIApplication::createFontMenu },
        { "fontSize", &UIApplication::createFontSizeMenu },
    };
    size_t i;
    for (i = 0; i < CORE_ARRAY_COUNT(MENUS); i++) {
        if (strcmp(MENUS[i].name, name) == 0) {
            return (this->*MENUS[i].make)(label);
        }
    }
    return NULL;
}

UIMenu *EmuWindow::describedMenu(const CoreJsonValue *m)
{
    const CoreJsonValue *base = jsonGet(m, "menu") != NULL
                                    ? emu_ui_common_menu(_o->ui, jsonText(jsonGet(m, "menu")))
                                    : m;
    const char *label = jsonText(jsonGet(base, "label"));
    UIMenu *menu = new UIMenu(label != NULL ? label : "");
    if (label == NULL || !addItems(menu, jsonGet(base, "items"), label) ||
        (base != m && !addItems(menu, jsonGet(m, "more"), label))) {
        uiError("a menu without a \"label\" or \"items\" (or \"menu\" and \"more\"):",
                label != NULL ? label : "");
    }
    return menu;
}

bool EmuWindow::addItems(UIMenu *menu, const CoreJsonValue *items, const char *label)
{
    size_t i;
    if (items == NULL || items->type != CORE_JSON_ARRAY) {
        return false;
    }
    for (i = 0; i < items->as.array.count; i++) {
        const CoreJsonValue *item = items->as.array.items[i];
        const char *id = jsonText(item);
        if (id == NULL && jsonText(jsonGet(item, "setting")) != NULL) {   /* inline */
            addSetting(menu, jsonText(jsonGet(item, "setting")), true);
        } else if (id == NULL && jsonGet(item, "items") != NULL) {   /* one of its own */
            menu->addSubmenu(describedMenu(item));
        } else if (id == NULL) {   /* one of the application's submenus */
            const char *name = jsonText(jsonGet(item, "submenu"));
            const char *text = jsonText(jsonGet(item, "label"));
            UIMenu *sub = name != NULL && text != NULL ? applicationMenu(name, text) : NULL;
            if (sub == NULL) {
                uiError("an item that is no command, setting or submenu in", label);
            } else {
                menu->addSubmenu(sub);
            }
        } else if (strcmp(id, "-") == 0) {
            menu->addSeparator();
        } else if (id[0] == '@') {
            addSetting(menu, id + 1, false);
        } else if (!commands().exists(id)) {
            uiError("a menu's item of no command:", id);
        } else {
            menu->addCommand(id);
        }
    }
    return true;
}

void EmuWindow::buildInterface()
{
    const CoreJsonValue *menus = emu_ui_menus(_o->ui), *status = emu_ui_status(_o->ui);
    const CoreJsonValue *own = jsonGet(_o->ui->own, "commands");
    UIMenuBar *bar = new UIMenuBar(&commands());
    UIStatusBar *line = new UIStatusBar(&commands());
    size_t i;
    for (i = 0; menus != NULL && menus->type == CORE_JSON_ARRAY && i < menus->as.array.count;
         i++) {
        const CoreJsonValue *m = menus->as.array.items[i];
        if (jsonText(m) != NULL) {
            m = emu_ui_common_menu(_o->ui, jsonText(m));
        }
        if (m == NULL) {
            uiError("no common menu", jsonText(menus->as.array.items[i]));
            continue;
        }
        bar->addMenu(describedMenu(m));
    }
    for (i = 0; status != NULL && status->type == CORE_JSON_ARRAY && i < status->as.array.count;
         i++) {
        line->addCommand(jsonText(status->as.array.items[i]));
    }
    for (i = 0; own != NULL && own->type == CORE_JSON_OBJECT && i < own->as.object.count; i++) {
        if (!commands().exists(own->as.object.members[i].key.ptr)) {
            uiError("a command described that the program has not:",
                    own->as.object.members[i].key.ptr);
        }
    }
    setBars(bar, line);
}


bool EmuWindow::onStart(int argc, char **argv)
{
    CORE_UNUSED(argc);
    CORE_UNUSED(argv);
    _view = new UIPictureView();
    _view->setListener(this);
    _view->addPassKey(PLAT_SCANCODE_G, PLAT_MOD_CTRL | PLAT_MOD_ALT);
    root()->setDocumentWidget(_view);
    if (_o->ui == NULL) {
        fprintf(stderr, "%s: no description (data/emulators)\n", _program.cStr());
        return false;
    }
    bind("menu.activate", UI_ACTION(EmuWindow, activateMenu));
    bind("machine.capture", UI_ACTION(EmuWindow, capture));
    bind("machine.pause", UI_ACTION(EmuWindow, pause), UI_CONDITION(EmuWindow, notDebugging));
    bind("machine.reset", UI_ACTION(EmuWindow, reset), UI_CONDITION(EmuWindow, notDebugging));
    bind("app.exit", UI_ACTION(EmuWindow, exit));
    bind("options.input", UI_ACTION(EmuWindow, editInput), UI_CONDITION(EmuWindow, hasInput));
    bind("options.sound", UI_ACTION(EmuWindow, sound));
    bind("options.fullSpeed", UI_ACTION(EmuWindow, fullSpeed));
    bind("view.monitor", UI_ACTION(EmuWindow, editMonitor), UI_CONDITION(EmuWindow, hasGpu));
    bindCommands();
    buildInterface();
    initScreens();
    if (!_uiError.empty()) {   /* the description and the program's code disagree */
        fprintf(stderr, "%s: %s\n", _program.cStr(), _uiError.cStr());
        return false;
    }
    showTitle();
    applyScreen();
    _view->setFocus();
    emu_pace_restart(&_pace, machineNow());
    addTimer(0, false, UI_ACTION(EmuWindow, turn));
    return true;
}

void EmuWindow::onStop()
{
    closeMonitorDialog();   /* before the screen goes */
}

void EmuWindow::onCloseRequest()
{
    quit(0);   /* closed by the user */
}

void EmuWindow::pictureMotion(int dx, int dy, int width, int height)
{
    CORE_UNUSED(dx);
    CORE_UNUSED(dy);
    CORE_UNUSED(width);
    CORE_UNUSED(height);
}

void EmuWindow::pictureButtons(unsigned buttons)
{
    CORE_UNUSED(buttons);
}

/* ---- Menus and bars -------------------------------------------------------- */

void EmuWindow::setBars(UIMenuBar *bar, UIStatusBar *status)
{
    bar->setActivateCommand("menu.activate");
    root()->setMenuBar(bar);
    root()->setStatusBar(status);
}

void EmuWindow::showTitle()
{
    CoreStrBuf title;
    core_strbuf_init(&title);
    titleText(&title);
    if (started() && inputCaptor() != NULL) {
        core_strbuf_append_cstr(&title, " - captured: Ctrl+Alt+G or Right Ctrl releases");
    }
    setTitle(core_strbuf_cstr(&title));
    core_strbuf_fini(&title);
}

void EmuWindow::hold(bool on)
{
    _held = on;
    emu_pace_restart(&_pace, machineNow());
}

/* ---- Commands ------------------------------------------------------------ */

/* Right Ctrl: the host key ends a capture, else opens the menus. */
void EmuWindow::activateMenu()
{
    if (inputCaptor() != NULL) {
        capture();
    } else {
        root()->menuBar()->activate();
    }
}

void EmuWindow::capture()
{
    if (inputCaptor() != NULL) {
        releaseInput();
    } else if (!captureInput(_view)) {
        messageBox("Capture",
                   _hasMouse ? "The keyboard and the mouse could not be captured: another "
                               "program holds them."
                             : "The keyboard could not be captured: another program holds it.",
                   UI_MESSAGE_OK);
    }
    showTitle();
}

bool EmuWindow::notDebugging()
{
    return _server == NULL;
}

void EmuWindow::reset()
{
    machineReset();
    emu_pace_restart(&_pace, machineNow());
}

void EmuWindow::exit()
{
    quit(0);
}

void EmuWindow::pause()
{
    _paused = !_paused;
    emu_pace_restart(&_pace, machineNow());   /* paused time is not owed */
}

/* The dialog changes the mappings as they are chosen: OK keeps them, Cancel reads the file
 * again. */
bool EmuWindow::hasInput()
{
    return _input != NULL;
}

void EmuWindow::editInput()
{
    EmuInputDialog dialog(_input);
    CoreError err;
    hold(true);
    if (dialog.exec(root()) == UI_COMMAND_OK) {
        if (emu_input_save(_input, &err) != CORE_STATUS_OK) {
            showError("Input", err);
        }
    } else {
        emu_input_load(_input, &err);
    }
    hold(false);
}

void EmuWindow::sound()
{
    if (*_audio != NULL) {
        emu_audio_close(*_audio);
        *_audio = NULL;
    } else {
        *_audio = emu_audio_open(_sound, _program.cStr());
    }
}

bool EmuWindow::releaseAudio()
{
    bool on = *_audio != NULL;
    emu_audio_close(*_audio);
    *_audio = NULL;
    return on;
}

void EmuWindow::adoptMachine(EmuSound *sound, uint64_t hz, uint64_t frame, bool audio)
{
    _sound = sound;
    emu_pace_init(&_pace, hz, frame, 0);
    emu_pace_restart(&_pace, machineNow());
    if (audio) {
        *_audio = emu_audio_open(_sound, _program.cStr());
    }
}

void EmuWindow::fullSpeed()
{
    _unlimited = !_unlimited;
    emu_pace_restart(&_pace, machineNow());
}

/* ---- Running ------------------------------------------------------------- */

bool EmuWindow::machineWantsFullSpeed()
{
    return false;
}

EmuTime EmuWindow::machinePictureAt()
{
    return 0;
}

/* Up to where the clock is or, at full speed, frames for a slice of host
 * time; the clock then starts again from there (no time is owed). */
bool EmuWindow::runTurn(int *result)
{
    bool fast = _unlimited || machineWantsFullSpeed();
    uint64_t start = plat_time_ns();
    do {
        if (!machineRun(emu_pace_target(&_pace, machineNow(), fast), result)) {
            return false;
        }
    } while (fast && plat_time_ns() - start < FAST_TURN_NS);
    if (fast) {
        emu_pace_restart(&_pace, machineNow());
    }
    return true;
}

EmuTime EmuWindow::nowOf(void *user)
{
    return static_cast<EmuWindow *>(user)->machineNow();
}

void EmuWindow::turn()
{
    int result = 0;
    bool waiting = false;
    if (_shot) {
        quit(screenshot() ? 0 : EMU_EXIT_FAILED);
        return;
    }
    if (_input != NULL) {
        emu_input_poll(_input);
    }
    if (_server != NULL) {
        waiting = !rdp_server_running(_server);
        if (!emu_debug_turn(_server, &_pace, nowOf, this, _unlimited,
                            waiting ? STOPPED_WAIT_MS : 0)) {
            quit(0);   /* the emulator gives the program's status */
            return;
        }
    } else if (!_paused && !_held && !runTurn(&result)) {
        quit(result);
        return;
    }
    machineDraw();
    followSystem();   /* the monitor may change with the machine (its model, its mode) */
    _shot = _o->screenshot != NULL &&
            machineNow() >= (EmuTime)(_o->screenshot_at * (double)_pace.hz);
    addTimer(waiting || _unlimited || machineWantsFullSpeed()
                 ? 0
                 : emu_pace_next_frame_ns(&_pace, machineNow(), machinePictureAt()),
             false, UI_ACTION(EmuWindow, turn));
}

/* The window as it shows (painted by the frame before this turn). */
bool EmuWindow::screenshot()
{
    UIPixels p;
    return pixels(&p) && emu_write_png(_o->screenshot, p.data, p.stride, p.width, p.height);
}

/* ---- Files ----------------------------------------------------------------------- */

void EmuWindow::showError(const char *title, const CoreError &error)
{
    messageBox(title, error.message, UI_MESSAGE_OK);
}

static void addFile(void *user, const char *name)
{
    CoreStr none = CORE_STR_LIT("");
    ((UICompletions *)user)->add(core_str_from_cstr(name), none, none, none, -1, UI_TOKEN_TEXT,
                                 0);
}

bool EmuWindow::pickInArchive(const char *title, const char *path, EmuOpenableFn openable,
                              UIString *entry)
{
    UICompletions files;
    CoreError err;
    if (!emu_archive_files(path, openable, addFile, &files, &err)) {
        showError(title, err);
        return false;
    }
    if (files.count() > 1) {
        UIPickDialog pick("Open from the archive", files);
        if (pick.exec(root()) != UI_COMMAND_OK) {
            return false;
        }
        entry->set(files.at(pick.picked()).label, files.at(pick.picked()).labelLength);
        return true;
    }
    entry->set(files.at(0).label, files.at(0).labelLength);
    return true;
}
