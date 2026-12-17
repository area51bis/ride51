/*
 * emu/window/EmuWindow.h - An emulator standalone (D-051): the application
 * of the ui library every emulator program shares, with the machine's
 * screen, the common commands and the running.
 *
 * The screen (UIPictureView) fills the window between the bars and has
 * the focus: every key goes to the machine by its position (the host's
 * layout does not matter), except Right Ctrl, which opens the menus (Esc
 * gives the keyboard back), and Ctrl+Alt+G.
 *
 * Common commands:
 *   machine.capture    Capture (Ctrl+Alt+G, QEMU's): every key goes to the
 *                      machine, also those the desktop keeps (Alt+Tab,
 *                      Super), and the mouse (where the machine has one) is
 *                      the machine's alone, by its movement; Ctrl+Alt+G
 *                      again or Right Ctrl (the host key, VirtualBox's)
 *                      releases it, as the title says
 *   machine.pause      Pause (not while a debugger drives it)
 *   machine.reset      Reset (machineReset; not while a debugger drives it)
 *   options.input      Input... (with setInput: the controllers' mappings, D-112;
 *                      EmuInputDialog; OK keeps them in input.json, Cancel reads it again)
 *   options.sound      Sound
 *   view.monitor       Monitor... (where the GPU draws the window): the monitor's type,
 *                      its color, the shader and its parameters, modeless (below)
 *   options.fullSpeed  Full speed (no pacing to real time); the machine
 *                      may also ask for it a while (machineWantsFullSpeed:
 *                      a tape loading)
 *   app.exit           Exit
 *   menu.activate      Right Ctrl: the menus, or the end of a capture
 *
 * The window's own settings (common.json's, D-135 phase 3; EmuWindowScreen.cpp), where the
 * GPU draws it (UIApplication::setGpu): how the machine's picture is drawn. The monitor's type
 * ("monitorType") sets the shader (Sharp; Smooth; CRT, data/shaders/crt.glsl, as the machine's
 * output reaches it: screenSignal; LCD, lcd.glsl) and its parameters (its file's,
 * emu_shader.h: the CRT's scan lines, beam, mask, curvature, glow, brightness) and the tube's
 * persistence: Default the description's ("screen", as the settings file's: the machine's own
 * screen, a Game Gear's LCD), else common.json's defaults (CRT); CRT, LCD (TFT), LCD (STN)
 * common.json's "monitors"; Custom the user's. The tube's color ("tube": a monochrome tube's)
 * and persistence go to the GPU before the shader (plat_window_set_tube). Chosen in View ▸
 * Monitor... (view.monitor: EmuMonitorDialog, modeless); kept in the settings file ("screen")
 * unless the command line gives them (the shader: --shader), each system's its own (a program
 * of several: ride-sms's Game Gear and Master System, by the system of the machine's value). A
 * shader's file missing or wrong is the description's error. Without the GPU View ▸ Monitor...
 * is disabled, the picture sharp.
 *
 * Every emulator is described (D-135, options()->ui: emu_front.h): its commands' labels and
 * shortcuts, its menus and its status bar come from the description; its code binds each of its
 * commands to what it does (bindCommands: bind, bindFile, whose dialog the description gives), and
 * buildInterface makes the bars. A setting is an item ("setting.<id>", a toggle) or a submenu of
 * its values ("setting.<id>.<value>"); what is checked and what a click does are the emulator's
 * (settingValue, settingChoose), and a setting that switches the machine on again is off while a
 * debugger drives it (settingEnabled). A command described and not bound, or bound and not
 * described, is an error: the window does not start (the reason on stderr).
 *
 * The machine runs in turns of the app loop (a timer): each reads the gamepads (setInput's
 * controllers) and runs it up to
 * where the clock is (emu_pace), or, at full speed, for a slice of host
 * time drawing once (so the picture costs little), or serves the
 * debugger; while the
 * debugger has it stopped a turn waits a few milliseconds for requests,
 * so they are answered at once and the window still responds. With
 * --screenshot, the window is saved after that much emulated time and the
 * program ends.
 *
 * Ownership: the emulator gives its options, sound and the audio it may
 * have opened (the window closes and reopens it), and the debugger's
 * server while debugging.
 * Thread-safety: UI thread only.
 */
#ifndef EMU_WINDOW_EMU_WINDOW_H
#define EMU_WINDOW_EMU_WINDOW_H

#include "core/str.h"
#include "emu/front/emu_front.h"
#include "emu/front/emu_input.h"
#include "emu/window/EmuMonitorDialog.h"
#include "ui/UIApplication.h"
#include "ui/widgets/UIPictureView.h"

class UIMenuBar;
class UIStatusBar;

class EmuWindow : public UIApplication, protected UIPictureListener, private EmuMonitorHost {
public:
    /* `program` names it ("ride-zx"); `hz` and `frame` are the machine's
     * clock and frame (the pacing); `hasMouse`: the machine has one, so
     * capture takes it too. */
    EmuWindow(const char *program, const EmuOptions *options, EmuSound *sound,
              EmuAudio **audio, uint64_t hz, uint64_t frame, bool hasMouse);
    virtual ~EmuWindow();

    /* While debugging: the server the turns serve (pausing is then the
     * debugger's). */
    void setDebugServer(RdpServer *server) { _server = server; }
    /* The machine's controllers (before it runs; the emulator's): Options ▸ Input... and the
     * gamepads read at each turn. */
    void setInput(EmuInput *input) { _input = input; }
    /* The files a ZIP archive's are picked from (a file command's "zip"). */
    void setOpenable(EmuOpenableFn openable) { _openable = openable; }

    virtual bool commandChecked(UICommandId id);
    virtual bool commandEnabled(UICommandId id);
    virtual void commandExecute(UICommandId id);

protected:
    /* ---- What the emulator gives ------------------------------------- */

    virtual EmuTime machineNow() = 0;
    /* Runs the machine up to `target`. False when it ended (its exit
     * status in *result, why on stderr). */
    virtual bool machineRun(EmuTime target, int *result) = 0;
    /* The reset button: the machine starts again (what it keeps is the
     * emulator's to say). */
    virtual void machineReset() = 0;
    /* Whether the machine should run at full speed now (default: no). */
    virtual bool machineWantsFullSpeed();
    /* The machine's picture to view(), if it changed. */
    virtual void machineDraw() = 0;
    /* Where the machine's last picture ended, the turns' phase
     * (emu_pace_next_frame_ns; default 0: its pictures end on its frames). */
    virtual EmuTime machinePictureAt();
    /* After the common commands are added: the emulator's commands and
     * its menus and bars (with the helpers below); default: the description's (D-135), after
     * bindCommands. */
    virtual void bindCommands();
    virtual void buildInterface();
    /* The title before the capture's note ("ride-zx - game.tap"), appended. */
    virtual void titleText(CoreStrBuf *out) = 0;

    /* A setting's value now (a choice's index, a toggle's 0 or 1); default: the command
     * line's. */
    virtual int settingValue(int index);
    /* The user chose `value` of setting `index` (a toggle: the other one). */
    virtual void settingChoose(int index, int value);
    /* Whether the setting can change now; default: not one that switches the machine on
     * again while debugging. A choice's value: default, as its setting. */
    virtual bool settingEnabled(int index);
    virtual bool settingValueEnabled(int index, int value);
    /* The machine's video output (the CRT shader's: composite blurs across); default
     * composite. Asked at each turn. */
    enum Signal { SIGNAL_RGB, SIGNAL_COMPOSITE };
    virtual Signal screenSignal();
    /* The monitor's lines in the picture (the CRT shader's; a picture of half lines: half its
     * rows); default its rows. Asked at each turn. */
    virtual int screenLines();
    /* The name a save dialog of command `id` proposes; default: its description's. */
    virtual const char *fileName(const char *id, const char *described);

    /* UIPictureListener: the emulator's keys; the mouse ignored here. */
    virtual void pictureMotion(int dx, int dy, int width, int height);
    virtual void pictureButtons(unsigned buttons);

    virtual bool onStart(int argc, char **argv);
    virtual void onStop();
    virtual void onCloseRequest();
    virtual void readSettings(const CoreJsonValue *doc);
    virtual void writeSettings(CoreJsonWriter *w);

    /* ---- Helpers ---------------------------------------------------------- */

    /* A described command's code (D-135): its action and when it is enabled; a file's, the
     * path chosen and (in a ZIP archive) its entry, else NULL. */
    typedef void (EmuWindow::*FileAction)(const char *path, const char *entry);
    void bind(const char *id, Action action, Condition enabled = NULL);
    void bindFile(const char *id, FileAction action, Condition enabled = NULL);
    /* A choice's value `value` of setting `index` as its id, and back (-1: none). */
    const char *settingValueId(int index, int value) const;
    int settingValueOf(int index, const char *valueId) const;
    /* The id of the value setting `id` has now (a choice's). */
    const char *settingNow(const char *id);
    /* Whether setting `index` is the one named `id`. */
    bool isSetting(int index, const char *id) const;

    /* The emulator replaces its machine (another model): before, the audio
     * is closed (it reads the old machine's sound) and whether it was on is
     * returned; after, the window follows the new machine's sound, clock
     * and frame, and the audio is opened again if it was on. */
    bool releaseAudio();
    void adoptMachine(EmuSound *sound, uint64_t hz, uint64_t frame, bool audio);

    UIPictureView *view() const { return _view; }
    const EmuOptions *options() const { return _o; }
    /* The machine holds still (a dialog is open); time held is not owed. */
    void hold(bool on);
    /* The title again (after what titleText says changed). */
    void showTitle();
    /* A message box with `error`'s message. */
    void showError(const char *title, const CoreError &error);
    /* Which file of the ZIP archive at `path` to open, among those the emulator opens
     * (`openable`): the only one, or the one picked in a list (false: none, or the archive
     * could not be read, said in a message box titled `title`). */
    bool pickInArchive(const char *title, const char *path, EmuOpenableFn openable,
                       UIString *entry);
    /* Browse tape: the tape's blocks in a list (tape_describe; the current one marked), the
     * one picked in `block` (false: none). In EmuWindowTape.cpp, linked only into the
     * emulators with tapes. */
    bool pickTapeBlock(const struct Tape *tape, size_t *block);
    /* No debugger drives the machine (setDebugServer): what makes it again or switches it on
     * is the user's. */
    bool notDebugging();

private:
    UIString      _program;
    const EmuOptions *_o;
    EmuSound     *_sound;
    EmuAudio    **_audio;
    RdpServer    *_server;
    EmuInput     *_input;
    UIPictureView *_view;
    EmuPace       _pace;
    bool          _hasMouse;
    bool          _paused, _held, _unlimited;
    bool          _shot;      /* the screenshot is due at the next turn */

    struct FileBinding {
        UICommandId id;   /* the command table's copy */
        FileAction  action;
        Condition   enabled;
    };
    CoreArray     _files;       /* FileBinding */
    EmuOpenableFn _openable;
    UIString      _uiError;     /* the first disagreement of the description and the code */
    int           _shader;      /* the shader the GPU has (a value of "shader"), -1: none */

    /* Each shader's parameters (by its value of "shader"; the GPU's own: none). Each system's
     * window settings (one, of no system, unless a setting's values have systems:
     * _systemSetting), each shader's parameters' values with them; _screen the machine's
     * now. */
    enum { SCREENS_MAX = 8 };
    struct Screen {
        const char *system;
        int         values[EMU_SETTINGS_MAX];
        float       params[SHADERS_MAX + 1][EMU_SHADER_PARAMS_MAX];   /* [TUBE]: the tube's */
    };
    EmuShaderParams _shaders[SHADERS_MAX + 1];   /* [TUBE]: the tube's (Persistence) */
    Screen       *_screens;     /* SCREENS_MAX */
    int           _screenCount, _screen, _systemSetting;
    EmuMonitorDialog *_monitorDialog;   /* View ▸ Monitor..., once opened */

    void initScreens();
    /* The shader (but the command line's) and the parameters at their defaults. */
    void resetLook(Screen *screen);
    /* The shader and the parameters its type gives (common.json's "monitors": a "screen" as
     * the settings file's over the defaults; Default the description's, the machine's own);
     * Custom's untouched. */
    void presetScreen(Screen *screen);
    int  screenNow();
    /* The machine's system's settings, if it changed (another model). */
    void followSystem();
    void takeScreen(int n);
    void readScreens(const CoreJsonValue *screen);
    void readScreen(const CoreJsonValue *from, Screen *screen);
    void readParams(const CoreJsonValue *from, int shader, Screen *screen);
    void writeParams(CoreJsonWriter *w, int shader, const Screen *screen);
    void writeScreen(CoreJsonWriter *w, const Screen *screen);
    bool readShader(int shader, char **text, CoreError *err);
    bool hasGpu();
    void editMonitor();
    void closeMonitorDialog();

    /* EmuMonitorHost: the machine's system's monitor. */
    virtual int                    choiceCount(int choice);
    virtual const char            *choiceLabel(int choice, int value);
    virtual int                    choice(int choice);
    virtual void                   setChoice(int choice, int value);
    virtual bool                   custom();
    virtual const EmuShaderParams &shaderParams(int shader);
    virtual float                  shaderParam(int shader, int param);
    virtual void                   setShaderParam(int shader, int param, float value);

    /* A setting's value, checked state and enabling, the window's own (common.json's) or the
     * emulator's (the virtuals). */
    int  valueOf(int index);
    void choose(int index, int value);
    bool enabledOf(int index, int value);
    /* The window's settings to the GPU (the shader read again if it changed; the tube). */
    void applyScreen();
    void applyTube();
    void showMonitor();
    int  commonIndex(const char *id) const;
    int  commonValue(const char *id) const;

    /* The setting of a "setting.<id>[.<value>]" command, and the value (-1: a toggle's);
     * false if it is none. */
    bool settingOf(UICommandId id, int *index, int *value) const;
    void uiError(const char *what, const char *id);
    /* A command's label and shortcut, the description's (false, an error, if it has none). */
    bool describedCommand(const char *id, UIString *outLabel, UIShortcut *outShortcut);
    /* Installs the bars; Right Ctrl activates the menu bar. */
    void setBars(UIMenuBar *bar, UIStatusBar *status);
    const FileBinding *fileBinding(UICommandId id) const;
    void runFile(const FileBinding &f);
    void addSetting(UIMenu *into, const char *id, bool inlined);
    UIMenu *applicationMenu(const char *name, const char *label);
    UIMenu *describedMenu(const CoreJsonValue *menu);
    bool addItems(UIMenu *menu, const CoreJsonValue *items, const char *label);

    void activateMenu();
    void capture();
    void pause();
    void sound();
    bool hasInput();
    void editInput();
    void fullSpeed();
    void exit();
    void reset();
    void turn();
    bool runTurn(int *result);
    bool screenshot();
    static EmuTime nowOf(void *user);
};

/* A member function of an emulator's window as a FileAction (bindFile). */
#define EMU_FILE_ACTION(Class, method) static_cast<EmuWindow::FileAction>(&Class::method)

#endif /* EMU_WINDOW_EMU_WINDOW_H */
