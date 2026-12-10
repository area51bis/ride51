/*
 * apps/dos51/window.cpp - The PC emulator standalone (D-051): an
 * EmuWindow (the screen, the common commands and the running) with the
 * PC's picture, keyboard and mouse.
 *
 *   File      Open program..., Drives..., Exit
 *   Machine   Capture keyboard and mouse (Ctrl+Alt+G), Pause, Reset
 *   Options   Sound, Full speed, CPU (386 DX, 486 DX), Video card (SVGA, VGA, EGA, CGA), Sound card
 *             (Sound Blaster 16, Pro 2, Pro, 2.0, AdLib, None), Memory manager
 *             (EMM386, EMM386 without EMS, None), DPMI host
 *   View      Style, Theme
 *   Status    Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 *
 * Open program... (while the shell runs, at its prompt) mounts the
 * program's directory at C:\NAME and types C:, CD \NAME and its name
 * (front_open). Drives... lists the mounts and mounts and unmounts
 * directories (Dos51DrivesDialog), at once.
 *
 * The CPU and the video and sound cards are the machine's hardware: they
 * start as the command line says (--cpu, --video, --sound) and are not kept
 * for the next run.
 * The memory managers are CONFIG.SYS's lines (D-059): the menu shows and
 * writes them (as --emm386 and --no-dpmi say until the first change).
 * A change takes effect when the machine restarts (Machine > Reset),
 * which the window offers at once.
 *
 * The picture keeps the 4:3 shape a monitor gave it and is drawn again
 * only when the adapter says it changed (pc_video_picture_key). Keys go to the
 * PC's keyboard by position; Right Ctrl is never the PC's (Left Ctrl is).
 *
 * The host's mouse moves the PS/2 mouse: its movement over the picture is
 * sent as counts that move the DOS driver's cursor (at its default
 * ratios) as far as the host's pointer moved, and the host's pointer is
 * hidden while the driver's cursor shows. Not captured, the two drift
 * apart where the program limits the cursor or changes the ratios, and
 * movement stops at the window's edges; captured, only the movement
 * counts.
 */
#include "dos51.h"

#include "core/alloc.h"
#include "Dos51DrivesDialog.h"
#include "emu/window/EmuWindow.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIMenuBar.h"
#include "ui/widgets/UIMessageBox.h"

class Dos51Window : public EmuWindow {
public:
    explicit Dos51Window(Front *front)
        : EmuWindow("dos51", &front->o->common, &front->m->sound, &front->audio,
                    front->m->config.cpu_hz, front->m->config.cpu_hz / 70u, true),
          _f(front), _cpu(front->o->cpu), _video(front->o->video), _sound(front->o->sound),
          _emm(front->o->dos.emm), _withoutDpmi(front->o->dos.without_dpmi),
          _memoryFixed(front->o->dos.memory_fixed),
          _picture(NULL), _width(0), _height(0)
    {
        setInitialSize(120, 47);   /* 960 x 720 dots of picture, and the bars */
        if (!_memoryFixed && front->o->dos.config_sys != NULL) {
            DosEmmMode emm = (DosEmmMode)_emm;
            if (dos_config_memory(front->o->dos.config_sys, &emm, &_withoutDpmi)) {
                _emm = emm;
            }
        }
        setDebugServer(front->server);
        setInput(front->controllers);
    }

    virtual ~Dos51Window() { core_free(_picture); }

protected:
    virtual EmuTime machineNow() { return pc_machine_now(_f->m); }

    virtual bool machineRun(EmuTime target, int *result)
    {
        return front_run(_f, target, result);
    }

    virtual void machineReset()
    {
        front_reset(_f);
    }

    virtual void buildInterface()
    {
        UIMenuBar *bar = new UIMenuBar(&commands());
        UIMenu *file = new UIMenu("&File");
        UIMenu *machine = new UIMenu("&Machine");
        addCommand("file.open", "&Open program...", UIShortcut(), UI_ACTION(Dos51Window, open),
                   UI_CONDITION(Dos51Window, atPrompt));
        addCommand("file.drives", "&Drives...", UIShortcut(), UI_ACTION(Dos51Window, drives));
        file->addCommand("file.open");
        file->addCommand("file.drives");
        file->addSeparator();
        file->addCommand("app.exit");
        addMachineItems(machine);
        bar->addMenu(file);
        bar->addMenu(machine);
        bar->addMenu(createMachineOptions(createOptionsMenu()));
        bar->addMenu(createViewMenu());
        setBars(bar, createStatusBar());
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_fmt(out, "dos51 - %s",
                               _f->o->dos.program != NULL ? _f->o->dos.program : "DOS");
    }

    /* The VGA's picture to the screen, if it changed. */
    virtual void machineDraw()
    {
        int width, height;
        view()->setPointerHidden(dos_mouse_shown(_f->dos));
        if (!front_picture_due(_f, &width, &height)) {
            return;
        }
        if (width != _width || height != _height) {
            core_free(_picture);
            _picture = width > 0 && height > 0
                           ? (uint32_t *)core_alloc((size_t)width * (size_t)height * 4u)
                           : NULL;
            _width = width;
            _height = height;
        }
        if (_picture != NULL) {
            UIImage image;
            pc_video_render(_f->m, _picture, width, width, height);
            image.pixels = _picture;
            image.width = width;
            image.height = height;
            image.stride = width;
            image.aspectW = 4;
            image.aspectH = 3;
            view()->setImage(image);
        }
    }

    virtual bool commandChecked(UICommandId id)
    {
        const Choice *c;
        if ((c = findChoice(id, CPUS, CORE_ARRAY_COUNT(CPUS))) != NULL) {
            return _cpu == c->value;
        }
        if ((c = findChoice(id, VIDEO_CARDS, CORE_ARRAY_COUNT(VIDEO_CARDS))) != NULL) {
            return _video == c->value;
        }
        if ((c = findChoice(id, SOUND_CARDS, CORE_ARRAY_COUNT(SOUND_CARDS))) != NULL) {
            return _sound == c->value;
        }
        if ((c = findChoice(id, MANAGERS, CORE_ARRAY_COUNT(MANAGERS))) != NULL) {
            return _emm == c->value;
        }
        if (id == UICommandId("options.dpmi")) {
            return !_withoutDpmi;
        }
        return EmuWindow::commandChecked(id);
    }

private:
    Front *_f;
    int    _cpu;            /* the machine of the next power-on: X86Model, */
    int    _video;          /* PcVideoAdapter, */
    int    _sound;          /* PcSoundCard */
    int    _emm;            /* and the memory managers of the next boot (DosEmmMode) */
    bool   _withoutDpmi;
    bool   _memoryFixed;    /* by the command line, until the menu changes them */

    /* ---- Choices of the Options menu: one of several, a command each -------- */

    static const Choice CPUS[2];
    static const Choice VIDEO_CARDS[4];
    static const Choice SOUND_CARDS[6];
    static const Choice MANAGERS[3];

    /* Options: the CPU and the cards (the machine's hardware), then the
     * memory managers (its CONFIG.SYS). */
    UIMenu *createMachineOptions(UIMenu *options)
    {
        addCommand("options.dpmi", "&DPMI host", UIShortcut(), UI_ACTION(Dos51Window, dpmi));
        options->addSeparator();
        options->addSubmenu(choiceMenu("&CPU", CPUS, CORE_ARRAY_COUNT(CPUS)));
        options->addSubmenu(choiceMenu("&Video card", VIDEO_CARDS,
                                       CORE_ARRAY_COUNT(VIDEO_CARDS)));
        options->addSubmenu(choiceMenu("Sound c&ard", SOUND_CARDS,
                                       CORE_ARRAY_COUNT(SOUND_CARDS)));
        options->addSubmenu(choiceMenu("&Memory manager", MANAGERS, CORE_ARRAY_COUNT(MANAGERS)));
        options->addCommand("options.dpmi");
        return options;
    }

    void chooseCpu(X86Model model)
    {
        if (_cpu != model) {
            _cpu = model;
            pc_machine_set_cpu(_f->m, model);
            machineChanged("CPU");
        }
    }

    void cpu386() { chooseCpu(X86_MODEL_386DX); }
    void cpu486() { chooseCpu(X86_MODEL_486DX); }

    void chooseVideo(PcVideoAdapter adapter)
    {
        if (_video != adapter) {
            _video = adapter;
            pc_machine_set_video(_f->m, adapter);
            machineChanged("Video card");
        }
    }

    void svga() { chooseVideo(PC_VIDEO_SVGA); }
    void vga() { chooseVideo(PC_VIDEO_VGA); }
    void ega() { chooseVideo(PC_VIDEO_EGA); }
    void cga() { chooseVideo(PC_VIDEO_CGA); }

    void chooseSound(PcSoundCard card)
    {
        if (_sound != card) {
            _sound = card;
            pc_machine_set_sound(_f->m, card);
            machineChanged("Sound card");
        }
    }

    void sb16() { chooseSound(PC_SOUND_SB16); }
    void sbPro2() { chooseSound(PC_SOUND_SBPRO2); }
    void sbPro() { chooseSound(PC_SOUND_SBPRO); }
    void sb2() { chooseSound(PC_SOUND_SB2); }
    void adlib() { chooseSound(PC_SOUND_ADLIB); }
    void noSound() { chooseSound(PC_SOUND_NONE); }

    void chooseMemory(DosEmmMode mode)
    {
        if (_emm != mode) {
            _emm = mode;
            memoryChanged();
        }
    }

    void emm386() { chooseMemory(DOS_EMM_EMS); }
    void emm386NoEms() { chooseMemory(DOS_EMM_NOEMS); }
    void noEmm() { chooseMemory(DOS_EMM_NONE); }

    void dpmi()
    {
        _withoutDpmi = !_withoutDpmi;
        memoryChanged();
    }

    /* CONFIG.SYS's lines, written for the next boot. */
    void memoryChanged()
    {
        CoreError err;
        const char *path = _f->o->dos.config_sys;
        if (path == NULL ||
            dos_config_set_memory(path, (DosEmmMode)_emm, _withoutDpmi, &err) != CORE_STATUS_OK) {
            messageBox("Memory manager", path == NULL ? "There is no CONFIG.SYS." : err.message,
                       UI_MESSAGE_OK);
            return;
        }
        _memoryFixed = false;
        dos_set_memory_fixed(_f->dos, false);
        machineChanged("Memory manager");
    }

    /* A change for the next power-on: restarting now is offered (not while
     * debugging). */
    void machineChanged(const char *title)
    {
        if (_f->server != NULL) {
            messageBox(title, "The change takes effect when the machine restarts.",
                       UI_MESSAGE_OK);
            return;
        }
        hold(true);
        if (messageBox(title, "The change takes effect when the machine restarts. Restart it now?",
                       UI_MESSAGE_YES_NO) == UI_COMMAND_YES) {
            machineReset();
        }
        hold(false);
    }

    /* ---- Files and drives ---------------------------------------------------- */

    /* The shell runs and no debugger drives the machine. */
    bool atPrompt() { return _f->server == NULL && dos_shell_running(_f->dos); }

    void open()
    {
        UIFileDialog dialog(UIFileDialog::MODE_OPEN, "Open program");
        CoreError err;
        dialog.addFilter("DOS programs", "*.exe;*.com;*.EXE;*.COM");
        dialog.addFilter("All files", "*");
        hold(true);
        if (dialog.exec(root()) == UI_COMMAND_OK && !front_open(_f, dialog.path().cStr(), &err)) {
            messageBox("Open program", err.message, UI_MESSAGE_OK);
        }
        hold(false);
    }

    void drives()
    {
        Dos51DrivesDialog dialog(_f);
        hold(true);
        dialog.exec(root());
        hold(false);
    }

    uint32_t *_picture;   /* the VGA's dots */
    int       _width, _height;

    /* ---- The screen's keyboard and mouse (UIPictureListener) ----------- */

    virtual void pictureKey(PlatScancode scancode, bool down)
    {
        front_key(_f, (unsigned)scancode, down);
    }

    /* The keyboard's typematic repeat: the make code again. */
    virtual void pictureKeyRepeat(PlatScancode scancode)
    {
        front_key(_f, (unsigned)scancode, true);
    }

    virtual void pictureMotion(int dx, int dy, int width, int height)
    {
        front_mouse_motion(_f, dx, dy, width, height);
    }

    virtual void pictureButtons(unsigned buttons) { front_mouse_buttons(_f, buttons); }
};

const Dos51Window::Choice Dos51Window::CPUS[2] = {
    { "options.cpu386", "&386 DX (with its 387)", X86_MODEL_386DX, UI_ACTION(Dos51Window, cpu386) },
    { "options.cpu486", "&486 DX", X86_MODEL_486DX, UI_ACTION(Dos51Window, cpu486) },
};

const Dos51Window::Choice Dos51Window::VIDEO_CARDS[4] = {
    { "options.videoSvga", "&SVGA (S3 Trio64, VESA)", PC_VIDEO_SVGA, UI_ACTION(Dos51Window, svga) },
    { "options.videoVga", "&VGA", PC_VIDEO_VGA, UI_ACTION(Dos51Window, vga) },
    { "options.videoEga", "&EGA", PC_VIDEO_EGA, UI_ACTION(Dos51Window, ega) },
    { "options.videoCga", "&CGA", PC_VIDEO_CGA, UI_ACTION(Dos51Window, cga) },
};

const Dos51Window::Choice Dos51Window::SOUND_CARDS[6] = {
    { "options.soundSb16", "Sound Blaster &16", PC_SOUND_SB16, UI_ACTION(Dos51Window, sb16) },
    { "options.soundSbPro2", "Sound Blaster Pro &2", PC_SOUND_SBPRO2,
      UI_ACTION(Dos51Window, sbPro2) },
    { "options.soundSbPro", "Sound Blaster &Pro", PC_SOUND_SBPRO, UI_ACTION(Dos51Window, sbPro) },
    { "options.soundSb2", "Sound Blaster 2.&0", PC_SOUND_SB2, UI_ACTION(Dos51Window, sb2) },
    { "options.soundAdlib", "&AdLib", PC_SOUND_ADLIB, UI_ACTION(Dos51Window, adlib) },
    { "options.soundNone", "&None (PC speaker)", PC_SOUND_NONE, UI_ACTION(Dos51Window, noSound) },
};

const Dos51Window::Choice Dos51Window::MANAGERS[3] = {
    { "options.emm386", "&EMM386 (EMS, VCPI, upper memory)", DOS_EMM_EMS,
      UI_ACTION(Dos51Window, emm386) },
    { "options.emm386NoEms", "EMM386 &without EMS (NOEMS)", DOS_EMM_NOEMS,
      UI_ACTION(Dos51Window, emm386NoEms) },
    { "options.noEmm", "&None (real mode)", DOS_EMM_NONE, UI_ACTION(Dos51Window, noEmm) },
};

int window_run(Front *front)
{
    Dos51Window app(front);
    return app.run(0, NULL);
}
