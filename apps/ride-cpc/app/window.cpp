/*
 * apps/ride-cpc/app/window.cpp - The CPC emulator standalone (D-051): an
 * EmuWindow (the screen, the common commands and the running) with the
 * CPC's picture and keyboard.
 *
 *   File      Open... (a snapshot, a tape or a disk, or a ZIP archive of them:
 *             its only one, or the one picked), Save snapshot..., Exit
 *   Machine   Capture keyboard (Ctrl+Alt+G), Pause, Reset; Model (Amstrad
 *             CPC 464, 6128: switched on at once), CRTC (Default, the
 *             model's, or types 0-4: the machine switched on again with it)
 *   Tape      Play (PLAY down: the tape turns while the motor runs), Rewind,
 *             Browse... (the blocks: the one picked is where it goes on
 *             from), Eject; Fast load (each record the firmware reads at
 *             once, the rest at full speed while it loads; off: as on the
 *             machine). Open puts a tape in with PLAY down; RUN" (|TAPE
 *             first on the 6128) loads it.
 *   Disk      Drive (A, B), Insert... (a .dsk, or from a ZIP archive; on a 464
 *             the 6128 is made),
 *             Eject, Save as..., Write protect. A disk's changes are
 *             written back to its file when it is ejected or ride-cpc ends.
 *   Options   Sound, Full speed
 *   View      Style, Theme
 *   Status    Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * as data/emulators/ride-cpc.json describes them (D-135): here what each does.
 * While a debugger drives the machine, Open, Model, CRTC, Reset and Pause
 * are its, and a disk goes in only on the 6128.
 *
 * The picture is the monitor's (768 x 560: a row a half line); it is
 * drawn again after each complete picture.
 *
 * Keys by position (front_key); Right Ctrl is never the CPC's.
 */
#include "ride_cpc.h"

#include "emu/window/EmuWindow.h"
#include "ui/widgets/UIMessageBox.h"

#include <string.h>

class RideCpcWindow : public EmuWindow {
public:
    explicit RideCpcWindow(Front *front)
        : EmuWindow("ride-cpc", &front->o->common, &front->m->sound, &front->audio, CPC_CPU_HZ,
                    CPC_FRAME_TSTATES, false),
          _f(front), _drive(0), _crtcModel(front_setting(front->o, CPC_SET_CRTC) == 0)
    {
        memset(_picture, 0, sizeof _picture);
        setInitialSize(100, 40);
        setDebugServer(front->server);
        setInput(front->controllers);
        setOpenable(front_openable);
    }

    virtual bool commandChecked(UICommandId id)
    {
        if (id == UICommandId("tape.play")) {
            return _f->m->tape_pressed;
        }
        if (id == UICommandId("disk.writeProtect")) {
            return hasDisk() && cpc_machine_disk(_f->m, _drive)->write_protected;
        }
        return EmuWindow::commandChecked(id);
    }

protected:
    /* ---- Settings (D-135): the machine's state ---- */

    /* setting `index` as CPC_SET_* */
    int which(int index) const
    {
        int k = 0;
        while (k < CPC_SETTING_COUNT && !isSetting(index, CPC_SETTING_IDS[k])) {
            k++;
        }
        return k;
    }

    /* the picture's rows are half lines */
    virtual int screenLines() { return CPC_PICTURE_LINES; }

    /* the CTM644's RGB */
    virtual Signal screenSignal() { return SIGNAL_RGB; }

    virtual int settingValue(int index)
    {
        switch (which(index)) {
        case CPC_SET_MACHINE:
            return settingValueOf(index, _f->m->model->id);
        case CPC_SET_CRTC:
            return _crtcModel && _f->crtc == _f->m->model->crtc_type ? 0 : (int)_f->crtc + 1;
        case CPC_SET_FAST_LOAD:
            return _f->tape_traps ? 1 : 0;
        default:
            return (int)_drive;
        }
    }

    virtual void settingChoose(int index, int value)
    {
        switch (which(index)) {
        case CPC_SET_MACHINE:
            if (cpc_model_find(settingValueId(index, value)) != _f->m->model) {
                remake(cpc_model_find(settingValueId(index, value)));
            }
            break;
        case CPC_SET_CRTC:
            _crtcModel = value == 0;
            remake(_f->m->model);
            break;
        case CPC_SET_FAST_LOAD:
            front_set_tape_traps(_f, value != 0);
            break;
        default:
            _drive = (unsigned)value;
            break;
        }
    }

    /* ---- Commands (D-135): what each described one does ---- */

    virtual void bindCommands()
    {
        bindFile("file.open", EMU_FILE_ACTION(RideCpcWindow, open),
                 UI_CONDITION(RideCpcWindow, notDebugging));
        bindFile("file.saveSnapshot", EMU_FILE_ACTION(RideCpcWindow, saveSnapshot), NULL);
        bind("tape.play", UI_ACTION(RideCpcWindow, play), UI_CONDITION(RideCpcWindow, hasTape));
        bind("tape.rewind", UI_ACTION(RideCpcWindow, rewind), UI_CONDITION(RideCpcWindow, hasTape));
        bind("tape.browse", UI_ACTION(RideCpcWindow, browse), UI_CONDITION(RideCpcWindow, hasTape));
        bind("tape.eject", UI_ACTION(RideCpcWindow, eject), UI_CONDITION(RideCpcWindow, hasTape));
        bindFile("disk.insert", EMU_FILE_ACTION(RideCpcWindow, insertDisk),
                 UI_CONDITION(RideCpcWindow, canInsert));
        bind("disk.eject", UI_ACTION(RideCpcWindow, ejectDisk),
             UI_CONDITION(RideCpcWindow, hasDisk));
        bindFile("disk.saveAs", EMU_FILE_ACTION(RideCpcWindow, saveDisk),
                 UI_CONDITION(RideCpcWindow, hasDisk));
        bind("disk.writeProtect", UI_ACTION(RideCpcWindow, writeProtect),
             UI_CONDITION(RideCpcWindow, hasDisk));
    }

    virtual EmuTime machineNow() { return cpc_machine_now(_f->m); }

    virtual void machineReset() { cpc_machine_reset(_f->m); }

    /* Fast load: a program loading (typed in, the tape turning) at full speed. */
    virtual bool machineWantsFullSpeed() { return front_loading(_f); }

    virtual bool machineRun(EmuTime target, int *result)
    {
        CORE_UNUSED(result);
        cpc_machine_run(_f->m, target);
        return true;   /* a CPC runs until it is switched off */
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_fmt(out, "ride-cpc - %s",
                               _f->name[0] != '\0' ? _f->name : _f->m->model->name);
    }

    virtual void machineDraw()
    {
        if (front_picture_due(_f)) {
            UIImage image;
            front_render(_f, _picture, CPC_PICTURE_WIDTH);
            image.pixels = _picture;
            image.width = CPC_PICTURE_WIDTH;
            image.height = FRONT_PICTURE_HEIGHT;
            image.stride = CPC_PICTURE_WIDTH;
            view()->setImage(image);
        }
    }

    /* its pictures end where the CRTC's VSYNC puts them */
    virtual EmuTime machinePictureAt() { return cpc_machine_picture_at(_f->m); }

    virtual void pictureKey(PlatScancode scancode, bool down)
    {
        front_key(_f, (unsigned)scancode, down);
    }

private:
    Front   *_f;
    unsigned _drive;      /* the drive Disk's commands act on */
    bool     _crtcModel;  /* CRTC ▸ Default: each model's own type */
    uint32_t _picture[CPC_PICTURE_WIDTH * FRONT_PICTURE_HEIGHT];

    /* a disk on a 464 makes the 6128: not while debugging */
    bool canInsert() { return notDebugging() || cpc_machine_has_disks(_f->m); }

    /* The machine made again (another model, another CRTC): switched on. */
    void remake(const CpcModel *model)
    {
        CoreError err;
        bool audio = releaseAudio();
        if (_crtcModel) {
            _f->crtc = model->crtc_type;
        }
        if (!front_make_machine(_f, model, &err)) {
            messageBox("Model", err.message, UI_MESSAGE_OK);
        }
        adoptMachine(&_f->m->sound, CPC_CPU_HZ, CPC_FRAME_TSTATES, audio);
        showTitle();
    }

    /* ---- Files and the tape ------------------------------------------------ */

    bool hasTape() { return tape_loaded(&_f->m->tape); }

    void open(const char *path, const char *entry)
    {
        CoreError err;
        bool audio = releaseAudio();
        bool ok = front_open(_f, path, entry, false, NULL, &err);
        adoptMachine(&_f->m->sound, CPC_CPU_HZ, CPC_FRAME_TSTATES, audio);
        showTitle();
        if (!ok) {
            showError("Open", err);
        }
    }

    void saveSnapshot(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_save(_f, path, &err)) {
            showError("Save snapshot", err);
        }
    }

    void play() { cpc_machine_press_play(_f->m, !_f->m->tape_pressed); }

    void rewind()
    {
        cpc_machine_press_play(_f->m, false);
        tape_rewind(&_f->m->tape);
    }

    void eject() { cpc_machine_eject_tape(_f->m); }

    /* The block picked is where the tape goes on from, PLAY up. */
    void browse()
    {
        size_t block;
        if (pickTapeBlock(&_f->m->tape, &block)) {
            cpc_machine_press_play(_f->m, false);
            tape_seek(&_f->m->tape, block);
        }
    }

    /* ---- Disks ------------------------------------------------------------- */

    bool hasDisk()
    {
        return cpc_machine_has_disks(_f->m) && disk_present(cpc_machine_disk(_f->m, _drive));
    }

    void insertDisk(const char *path, const char *entry)
    {
        CoreError err;
        bool audio = releaseAudio();
        bool ok = front_insert_disk(_f, _drive, path, entry, &err);
        adoptMachine(&_f->m->sound, CPC_CPU_HZ, CPC_FRAME_TSTATES, audio);
        showTitle();
        if (!ok) {
            showError("Insert disk", err);
        }
    }

    void ejectDisk()
    {
        CoreError err;
        if (!front_eject_disk(_f, _drive, &err)) {
            showError("Eject disk", err);
        }
    }

    void saveDisk(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_save_disk(_f, _drive, path, &err)) {
            showError("Save disk as", err);
        }
    }

    void writeProtect()
    {
        Disk *disk = cpc_machine_disk(_f->m, _drive);
        disk->write_protected = !disk->write_protected;
    }
};

bool window_check(Front *front)
{
    EmuWindow *app = new RideCpcWindow(front);
    bool ok = app->startHeadless(0, NULL);
    app->stop();
    delete app;
    return ok;
}

int window_run(Front *front)
{
    EmuWindow *app = new RideCpcWindow(front);   /* its picture is too big for the stack */
    int result = app->run(0, NULL);
    delete app;
    return result;
}
