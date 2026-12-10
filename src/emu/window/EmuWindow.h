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
 *   options.fullSpeed  Full speed (no pacing to real time); the machine
 *                      may also ask for it a while (machineWantsFullSpeed:
 *                      a tape loading)
 *   app.exit           Exit
 *   menu.activate      Right Ctrl: the menus, or the end of a capture
 * and the helpers that place them (the emulator lays out its menus).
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
#include "ui/UIApplication.h"
#include "ui/widgets/UIPictureView.h"

class UIMenuBar;
class UIStatusBar;

class EmuWindow : public UIApplication, protected UIPictureListener {
public:
    /* `program` names it ("zx51"); `hz` and `frame` are the machine's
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

    virtual bool commandChecked(UICommandId id);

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
     * its menus and bars (with the helpers below). */
    virtual void buildInterface() = 0;
    /* The title before the capture's note ("zx51 - game.tap"), appended. */
    virtual void titleText(CoreStrBuf *out) = 0;

    /* UIPictureListener: the emulator's keys; the mouse ignored here. */
    virtual void pictureMotion(int dx, int dy, int width, int height);
    virtual void pictureButtons(unsigned buttons);

    virtual bool onStart(int argc, char **argv);
    virtual void onCloseRequest();

    /* ---- Helpers ---------------------------------------------------------- */

    /* One choice of a setting the emulator offers as a submenu (a model, a
     * card): its command, label, value and action. */
    struct Choice {
        const char           *id;
        const char           *label;
        int                   value;
        UIApplication::Action choose;
    };
    /* The choice whose command is `id`, or NULL. */
    static const Choice *findChoice(UICommandId id, const Choice *choices, size_t count);
    /* A submenu of the choices (their commands added). */
    UIMenu *choiceMenu(const char *title, const Choice *choices, size_t count);

    /* The emulator replaces its machine (another model): before, the audio
     * is closed (it reads the old machine's sound) and whether it was on is
     * returned; after, the window follows the new machine's sound, clock
     * and frame, and the audio is opened again if it was on. */
    bool releaseAudio();
    void adoptMachine(EmuSound *sound, uint64_t hz, uint64_t frame, bool audio);

    UIPictureView *view() const { return _view; }
    const EmuOptions *options() const { return _o; }
    /* Machine items: Capture, Pause, Reset. */
    void addMachineItems(UIMenu *menu);
    /* Options: Input... (with setInput), Sound, Full speed. */
    UIMenu *createOptionsMenu();
    /* View: Style, Theme. */
    UIMenu *createViewMenu();
    /* Menu, Capture, Pause, Exit. */
    UIStatusBar *createStatusBar();
    /* Installs the bars; Right Ctrl activates the menu bar. */
    void setBars(UIMenuBar *bar, UIStatusBar *status);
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

    void activateMenu();
    void capture();
    void pause();
    void sound();
    void editInput();
    void fullSpeed();
    void exit();
    void reset();
    void turn();
    bool runTurn(int *result);
    bool screenshot();
    static EmuTime nowOf(void *user);
};

#endif /* EMU_WINDOW_EMU_WINDOW_H */
