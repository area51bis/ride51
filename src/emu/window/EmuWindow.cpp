/*
 * emu/window/EmuWindow.cpp - An emulator standalone (see EmuWindow.h).
 */
#include "emu/window/EmuWindow.h"

#include "emu/window/EmuInputDialog.h"

#include "ui/widgets/UIMenuBar.h"
#include "ui/widgets/UIMessageBox.h"
#include "ui/widgets/UIPickDialog.h"
#include "ui/widgets/UIStatusBar.h"

#include "plat/time.h"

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
      _held(false), _unlimited(options->unlimited), _shot(false)
{
    emu_pace_init(&_pace, hz, frame, 0);
    setIcon(program);   /* data/icons/apps/<program>.ico: a cassette, a floppy disk (D-078) */
    if (options->style != NULL && strcmp(options->style, "modern") == 0) {
        setStyle(UI_STYLE_MODERN);
    }
}

EmuWindow::~EmuWindow()
{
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
    return UIApplication::commandChecked(id);
}

bool EmuWindow::onStart(int argc, char **argv)
{
    CORE_UNUSED(argc);
    CORE_UNUSED(argv);
    _view = new UIPictureView();
    _view->setListener(this);
    _view->addPassKey(PLAT_SCANCODE_G, PLAT_MOD_CTRL | PLAT_MOD_ALT);
    root()->setDocumentWidget(_view);
    addCommand("menu.activate", "&Menu",
               UIShortcut(PLAT_KEY_FROM_SCANCODE(PLAT_SCANCODE_RCTRL), 0),
               UI_ACTION(EmuWindow, activateMenu));
    addCommand("machine.capture",
               _hasMouse ? "&Capture keyboard and mouse" : "&Capture keyboard",
               UIShortcut('g', PLAT_MOD_CTRL | PLAT_MOD_ALT), UI_ACTION(EmuWindow, capture));
    addCommand("machine.pause", "&Pause", UIShortcut(), UI_ACTION(EmuWindow, pause),
               UI_CONDITION(EmuWindow, notDebugging));
    addCommand("machine.reset", "&Reset", UIShortcut(), UI_ACTION(EmuWindow, reset),
               UI_CONDITION(EmuWindow, notDebugging));
    addCommand("app.exit", "E&xit", UIShortcut(), UI_ACTION(EmuWindow, exit));
    if (_input != NULL) {
        addCommand("options.input", "&Input...", UIShortcut(), UI_ACTION(EmuWindow, editInput));
    }
    addCommand("options.sound", "&Sound", UIShortcut(), UI_ACTION(EmuWindow, sound));
    addCommand("options.fullSpeed", "&Full speed", UIShortcut(),
               UI_ACTION(EmuWindow, fullSpeed));
    buildInterface();
    showTitle();
    _view->setFocus();
    emu_pace_restart(&_pace, machineNow());
    addTimer(0, false, UI_ACTION(EmuWindow, turn));
    return true;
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

void EmuWindow::addMachineItems(UIMenu *menu)
{
    menu->addCommand("machine.capture");
    menu->addCommand("machine.pause");
    menu->addSeparator();
    menu->addCommand("machine.reset");
}

UIMenu *EmuWindow::createOptionsMenu()
{
    UIMenu *options = new UIMenu("&Options");
    if (_input != NULL) {
        options->addCommand("options.input");
        options->addSeparator();
    }
    options->addCommand("options.sound");
    options->addCommand("options.fullSpeed");
    return options;
}

UIMenu *EmuWindow::createViewMenu()
{
    UIMenu *view = new UIMenu("&View");
    view->addSubmenu(createStyleMenu("&Style"));
    view->addSubmenu(createThemeMenu("&Theme"));
    view->addSubmenu(createZoomMenu("&Zoom"));
    view->addSubmenu(createFontMenu("&Font"));
    view->addSubmenu(createFontSizeMenu("Font Si&ze"));
    return view;
}

UIStatusBar *EmuWindow::createStatusBar()
{
    UIStatusBar *status = new UIStatusBar(&commands());
    status->addCommand("menu.activate");
    status->addCommand("machine.capture");
    status->addCommand("machine.pause");
    status->addCommand("app.exit");
    return status;
}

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

const EmuWindow::Choice *EmuWindow::findChoice(UICommandId id, const Choice *choices,
                                               size_t count)
{
    size_t i;
    for (i = 0; i < count; i++) {
        if (id == UICommandId(choices[i].id)) {
            return &choices[i];
        }
    }
    return NULL;
}

UIMenu *EmuWindow::choiceMenu(const char *title, const Choice *choices, size_t count)
{
    UIMenu *menu = new UIMenu(title);
    size_t i;
    for (i = 0; i < count; i++) {
        addCommand(choices[i].id, choices[i].label, UIShortcut(), choices[i].choose);
        menu->addCommand(choices[i].id);
    }
    return menu;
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
