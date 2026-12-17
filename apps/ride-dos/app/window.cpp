/*
 * apps/ride-dos/app/window.cpp - The PC emulator standalone (D-051): an
 * EmuWindow (the screen, the common commands and the running) with the
 * PC's picture, keyboard and mouse.
 *
 *   File      Open program..., Drives..., Exit
 *   Machine   Capture keyboard and mouse (Ctrl+Alt+G), Pause, Reset
 *   Options   Sound, Full speed, CPU (386 DX, 486 DX), Video card (SVGA, VGA, EGA, CGA,
 *             MDA, Hercules), Monitor (RGB, Composite, Composite (new CGA)), Sound card
 *             (Sound Blaster 16, Pro 2, Pro, 2.0, AdLib, None), Memory manager
 *             (EMM386, EMM386 without EMS, None), DPMI host
 *   View      Style, Theme
 *   Status    Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * as data/emulators/ride-dos.json describes them (D-135): here what each does.
 *
 * Open program... (while the shell runs, at its prompt) mounts the
 * program's directory at C:\NAME and types C:, CD \NAME and its name
 * (front_open). Drives... lists the mounts and mounts and unmounts
 * directories (RideDosDrivesDialog), at once.
 *
 * The CPU and the video and sound cards are the machine's hardware: they
 * start as the command line says (--cpu, --video, --sound) and are not kept
 * for the next run. The monitor (--monitor; the CGA's: D-126) changes at
 * once, as one plugged in.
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
#include "ride_dos.h"

#include "core/alloc.h"
#include "RideDosDrivesDialog.h"
#include "emu/window/EmuWindow.h"
#include "ui/widgets/UIMessageBox.h"

#include <string.h>

class RideDosWindow : public EmuWindow {
public:
    explicit RideDosWindow(Front *front)
        : EmuWindow("ride-dos", &front->o->common, &front->m->sound, &front->audio,
                    front->m->config.cpu_hz, front->m->config.cpu_hz / 70u, true),
          _f(front), _cpu(front->o->cpu), _video(front->o->video),
          _monitor(front->o->monitor), _sound(front->o->sound),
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

    virtual ~RideDosWindow() { core_free(_picture); }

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

    /* ---- Settings (D-135): the next power-on's hardware, the monitor at once, CONFIG.SYS's
     * memory managers ---- */

    /* setting `index` as DOS_SET_* */
    int which(int index) const
    {
        int k = 0;
        while (k < DOS_SETTING_COUNT && !isSetting(index, DOS_SETTING_IDS[k])) {
            k++;
        }
        return k;
    }

    /* the MDA's and the Hercules' green tube, the CGA's on its monitor, the others' RGB */
    virtual Signal screenSignal()
    {
        const char *video = settingNow("video");
        return strcmp(video, "cga") == 0 && strcmp(settingNow("monitor"), "rgb") != 0
                   ? SIGNAL_COMPOSITE : SIGNAL_RGB;
    }

    virtual int settingValue(int index)
    {
        switch (which(index)) {
        case DOS_SET_CPU:     return settingValueOf(index, x86_model_info(_cpu)->id);
        case DOS_SET_VIDEO:   return settingValueOf(index, pc_video_adapter_name(_video));
        case DOS_SET_MONITOR: return settingValueOf(index, pc_video_monitor_name(_monitor));
        case DOS_SET_SOUND:   return settingValueOf(index, pc_sound_card_name(_sound));
        case DOS_SET_MEMORY:  return settingValueOf(index, front_memory_id((DosEmmMode)_emm));
        case DOS_SET_DPMI:    return _withoutDpmi ? 0 : 1;
        default:              return EmuWindow::settingValue(index);   /* the command line's */
        }
    }

    virtual void settingChoose(int index, int value)
    {
        const char *id = settingValueId(index, value);
        X86Model cpu;
        PcVideoAdapter video;
        PcVideoMonitor monitor;
        PcSoundCard sound;
        switch (which(index)) {
        case DOS_SET_CPU:
            if (x86_model_parse(id, &cpu) && cpu != _cpu) {
                _cpu = cpu;
                pc_machine_set_cpu(_f->m, cpu);
                machineChanged("CPU");
            }
            break;
        case DOS_SET_VIDEO:
            if (pc_video_adapter_parse(id, &video) && video != _video) {
                _video = video;
                pc_machine_set_video(_f->m, video);
                machineChanged("Video card");
            }
            break;
        case DOS_SET_MONITOR:   /* the CGA's: plugged in at once */
            if (pc_video_monitor_parse(id, &monitor)) {
                _monitor = monitor;
                pc_machine_set_video_monitor(_f->m, monitor);
            }
            break;
        case DOS_SET_SOUND:
            if (pc_sound_card_parse(id, &sound) && sound != _sound) {
                _sound = sound;
                pc_machine_set_sound(_f->m, sound);
                machineChanged("Sound card");
            }
            break;
        case DOS_SET_MEMORY:
            if (front_memory_of(id) != (DosEmmMode)_emm) {
                _emm = front_memory_of(id);
                memoryChanged();
            }
            break;
        case DOS_SET_DPMI:
            _withoutDpmi = value == 0;
            memoryChanged();
            break;
        default:   /* (no menu has them: the command line's) */
            EmuWindow::settingChoose(index, value);
            break;
        }
    }

    /* ---- Commands (D-135): what each described one does ---- */

    virtual void bindCommands()
    {
        bindFile("file.open", EMU_FILE_ACTION(RideDosWindow, open),
                 UI_CONDITION(RideDosWindow, atPrompt));
        bind("file.drives", UI_ACTION(RideDosWindow, drives));
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_fmt(out, "ride-dos - %s",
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

private:
    Front *_f;
    X86Model       _cpu;       /* the machine of the next power-on, */
    PcVideoAdapter _video;
    PcVideoMonitor _monitor;   /* (at once, not at the next power-on) */
    PcSoundCard    _sound;
    int    _emm;            /* and the memory managers of the next boot (DosEmmMode) */
    bool   _withoutDpmi;
    bool   _memoryFixed;    /* by the command line, until the menu changes them */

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

    void open(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_open(_f, path, &err)) {
            messageBox("Open program", err.message, UI_MESSAGE_OK);
        }
    }

    void drives()
    {
        RideDosDrivesDialog dialog(_f);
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

bool window_check(Front *front)
{
    RideDosWindow app(front);
    bool ok = app.startHeadless(0, NULL);
    app.stop();
    return ok;
}

int window_run(Front *front)
{
    RideDosWindow app(front);
    return app.run(0, NULL);
}
