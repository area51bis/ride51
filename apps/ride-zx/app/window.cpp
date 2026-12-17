/*
 * apps/ride-zx/app/window.cpp - The Spectrum emulator standalone (D-051): an
 * EmuWindow (the screen, the common commands and the running) with the
 * Spectrum's picture, keyboard, files and tape.
 *
 *   File      Open... (a snapshot or a tape, or a ZIP archive of them:
 *             with several, which one is asked), Save snapshot..., Exit
 *   Machine   Capture keyboard (Ctrl+Alt+G), Pause, Reset; Model (ZX
 *             Spectrum 48K, 128K: the other one is switched on at once,
 *             the tape kept), Late timings, Issue 2 board; Kempston
 *             joystick (the interface plugged in: the arrows move it,
 *             Left Alt fires)
 *   Tape      Play, Rewind, Browse... (the blocks: the one picked is where
 *             it goes on from), Eject; Fast load (standard blocks at once
 *             through the ROM, the rest at full speed while it loads),
 *             Detect loaders (a program reading the tape as a loader
 *             starts it, none for 2 s stops it). Open puts a tape in,
 *             stopped; LOAD "" (the 128K's Tape Loader) starts it.
 *   Options   Sound, Full speed, AY stereo (Mono, ABC, ACB)
 *   View      Style, Theme
 *   Status    Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * as data/emulators/ride-zx.json describes them (D-135): here what each does.
 * While a debugger drives the machine, Open, Model, Reset and Pause are
 * its. A snapshot of another model switches the model.
 *
 * The picture is the whole visible frame (352x296, border included) with
 * square pixels; it is drawn again after a frame in which the screen or
 * the border changed, or FLASH swapped.
 *
 * Keys by position (front_key); Right Ctrl is never the Spectrum's.
 */
#include "ride_zx.h"

#include "emu/window/EmuWindow.h"

#include <string.h>

class RideZxWindow : public EmuWindow {
public:
    explicit RideZxWindow(Front *front)
        : EmuWindow("ride-zx", &front->o->common, &front->m->sound, &front->audio,
                    front->m->model->cpu_hz, front->m->model->frame_tstates, false),
          _f(front), _drive(0)
    {
        memset(_picture, 0, sizeof _picture);
        setInitialSize(132, 58);   /* the picture three times, and the bars */
        setDebugServer(front->server);
        setInput(front->controllers);
        setOpenable(front_openable);
    }

    virtual bool commandChecked(UICommandId id)
    {
        if (id == UICommandId("tape.play")) {
            return _f->m->tape.playing;
        }
        if (id == UICommandId("disk.writeProtect")) {
            return hasDisk() && zx_machine_disk(_f->m, drive())->write_protected;
        }
        if (id == UICommandId("tape.detectLoaders")) {
            return _f->m->loader.on;
        }
        return EmuWindow::commandChecked(id);
    }

protected:
    /* ---- Settings (D-135): the machine's state ---- */

    /* setting `index` as ZX_SET_* */
    int which(int index) const
    {
        int k = 0;
        while (k < ZX_SETTING_COUNT && !isSetting(index, ZX_SETTING_IDS[k])) {
            k++;
        }
        return k;
    }

    /* the +2A's, the +3's and the Pentagon's RGB; the others' a television's */
    virtual Signal screenSignal()
    {
        const char *m = settingNow("machine");
        return strcmp(m, "plus2a") == 0 || strcmp(m, "plus3") == 0 || strcmp(m, "pentagon") == 0
                   ? SIGNAL_RGB : SIGNAL_COMPOSITE;
    }

    virtual int settingValue(int index)
    {
        switch (which(index)) {
        case ZX_SET_MACHINE:   return settingValueOf(index, _f->m->model->id);
        case ZX_SET_ROMS:
            return _f->roms == ZX_ROMS_COUNT
                       ? 0
                       : settingValueOf(index, zx_roms_id(front_rom_set(_f, _f->m->model)->roms));
        case ZX_SET_LATE:      return _f->late ? 1 : 0;
        case ZX_SET_ISSUE2:    return _f->issue2 ? 1 : 0;
        case ZX_SET_KEMPSTON:  return _f->m->kempston ? 1 : 0;
        case ZX_SET_FAST_LOAD: return _f->m->tape_traps ? 1 : 0;
        case ZX_SET_STEREO:    return settingValueOf(index, ay_stereo_name(_f->stereo));
        default:               return (int)drive();
        }
    }

    virtual void settingChoose(int index, int value)
    {
        const char *id = settingValueId(index, value);
        AyStereo stereo;
        ZxRoms roms;
        switch (which(index)) {
        case ZX_SET_MACHINE:   chooseModel(zx_model_find(id)); break;
        case ZX_SET_ROMS:      chooseRoms(zx_roms_of(id, &roms) ? roms : ZX_ROMS_COUNT); break;
        case ZX_SET_LATE:      front_set_late(_f, value != 0); break;
        case ZX_SET_ISSUE2:    front_set_issue2(_f, value != 0); break;
        case ZX_SET_KEMPSTON:  front_set_kempston(_f, value != 0); break;
        case ZX_SET_FAST_LOAD: front_set_tape_traps(_f, value != 0); break;
        case ZX_SET_STEREO:
            if (ay_stereo_of(id, &stereo)) {
                front_set_stereo(_f, stereo);
            }
            break;
        default:               _drive = (unsigned)value; break;
        }
    }

    /* Late timings but on the Pentagon (its timings do not drift), the issue 2 board where it
     * is not issue 3's, the ROMs the model runs, the model's drives. */
    virtual bool settingEnabled(int index)
    {
        switch (which(index)) {
        case ZX_SET_LATE:   return _f->m->model->late != ZX_LATE_NONE;
        case ZX_SET_ISSUE2: return !(_f->m->model->devices & ZX_DEVICE_ISSUE3);
        default:            return EmuWindow::settingEnabled(index);
        }
    }

    virtual bool settingValueEnabled(int index, int value)
    {
        ZxRoms roms;
        switch (which(index)) {
        case ZX_SET_ROMS:
            return notDebugging() && (!zx_roms_of(settingValueId(index, value), &roms) ||
                                      zx_model_rom_set(_f->m->model, roms) != NULL);
        case ZX_SET_DRIVE: return (unsigned)value < zx_machine_drive_count(_f->m);
        default:           return EmuWindow::settingValueEnabled(index, value);
        }
    }

    /* a disk saved as the model's format: TR-DOS's on the Beta 128, the +3's DSK */
    virtual const char *fileName(const char *id, const char *described)
    {
        return strcmp(id, "disk.saveAs") == 0 && !hasBeta() ? "disk.dsk" : described;
    }

    /* ---- Commands (D-135): what each described one does ---- */

    virtual void bindCommands()
    {
        bindFile("file.open", EMU_FILE_ACTION(RideZxWindow, open),
                 UI_CONDITION(RideZxWindow, notDebugging));
        bindFile("file.saveSnapshot", EMU_FILE_ACTION(RideZxWindow, saveSnapshot));
        bind("machine.resetDos", UI_ACTION(RideZxWindow, resetDos),
             UI_CONDITION(RideZxWindow, hasBeta));
        bind("tape.play", UI_ACTION(RideZxWindow, play), UI_CONDITION(RideZxWindow, hasTape));
        bind("tape.rewind", UI_ACTION(RideZxWindow, rewind), UI_CONDITION(RideZxWindow, hasTape));
        bind("tape.browse", UI_ACTION(RideZxWindow, browse), UI_CONDITION(RideZxWindow, hasTape));
        bind("tape.eject", UI_ACTION(RideZxWindow, eject), UI_CONDITION(RideZxWindow, hasTape));
        bind("tape.detectLoaders", UI_ACTION(RideZxWindow, detectLoaders));
        bindFile("disk.insert", EMU_FILE_ACTION(RideZxWindow, insertDisk),
                 UI_CONDITION(RideZxWindow, notDebugging));
        bind("disk.eject", UI_ACTION(RideZxWindow, ejectDisk), UI_CONDITION(RideZxWindow, hasDisk));
        bindFile("disk.saveAs", EMU_FILE_ACTION(RideZxWindow, saveDisk),
                 UI_CONDITION(RideZxWindow, hasDisk));
        bind("disk.writeProtect", UI_ACTION(RideZxWindow, writeProtect),
             UI_CONDITION(RideZxWindow, hasDisk));
    }

    virtual EmuTime machineNow() { return zx_machine_now(_f->m); }

    /* Fast load: what the ROM's trap cannot load (turbo blocks, custom
     * loaders) loads at full speed. */
    virtual bool machineWantsFullSpeed()
    {
        return _f->m->tape_traps && zx_machine_loading(_f->m);
    }

    virtual void machineReset() { zx_machine_reset(_f->m); }

    virtual bool machineRun(EmuTime target, int *result)
    {
        CORE_UNUSED(result);
        zx_machine_run(_f->m, target);
        return true;   /* a Spectrum runs until it is switched off */
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_fmt(out, "ride-zx - %s",
                               _f->name[0] != '\0' ? _f->name : _f->m->model->name);
    }

    /* After each frame, the picture if it changed (front_picture_due). */
    virtual void machineDraw()
    {
        if (front_picture_due(_f)) {
            UIImage image;
            zx_ula_render(&_f->m->ula, _picture, ZX_PICTURE_WIDTH);
            image.pixels = _picture;
            image.width = ZX_PICTURE_WIDTH;
            image.height = ZX_PICTURE_HEIGHT;
            image.stride = ZX_PICTURE_WIDTH;
            view()->setImage(image);
        }
    }

    /* ---- The keyboard (UIPictureListener) -------------------------------- */

    virtual void pictureKey(PlatScancode scancode, bool down)
    {
        front_key(_f, (unsigned)scancode, down);
    }

private:
    Front   *_f;
    unsigned _drive;      /* the drive Disk's commands act on */
    uint32_t _picture[ZX_PICTURE_WIDTH * ZX_PICTURE_HEIGHT];

    bool hasTape() { return tape_loaded(&_f->m->tape); }
    /* the Beta 128's drives (the Pentagon) or the +3's; a disk inserted on another model
     * makes the model of its format */
    bool hasDisks() { return zx_machine_drive_count(_f->m) > 0; }
    bool hasBeta() { return (_f->m->model->devices & ZX_DEVICE_BETA) != 0; }
    /* the drive chosen, the first if the model has not that one */
    unsigned drive() { return _drive < zx_machine_drive_count(_f->m) ? _drive : 0u; }
    bool hasDisk() { return hasDisks() && disk_present(zx_machine_disk(_f->m, drive())); }

    void open(const char *path, const char *entry)
    {
        CoreError err;
        bool audio = releaseAudio();
        bool ok = front_open(_f, path, entry, NULL, false, &err);
        machineMade(audio);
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

    /* After the front may have made another machine: the window follows
     * the one there is. */
    void machineMade(bool audio)
    {
        const ZxModel *model = _f->m->model;
        adoptMachine(&_f->m->sound, model->cpu_hz, model->frame_tstates, audio);
        showTitle();
    }

    /* Another model, switched on at once (not while debugging). */
    void chooseModel(const ZxModel *model)
    {
        CoreError err;
        bool audio;
        if (!notDebugging() || model == _f->m->model) {
            return;
        }
        audio = releaseAudio();
        if (front_make_machine(_f, model, &err)) {
            _f->name[0] = '\0';
        } else {
            showError("Model", err);
        }
        machineMade(audio);
    }

    /* The ROMs the model runs (ZX_ROMS_COUNT: its first), switched on at once. */
    void chooseRoms(ZxRoms roms)
    {
        CoreError err;
        bool audio;
        if (!notDebugging() || _f->roms == roms) {
            return;
        }
        audio = releaseAudio();
        if (front_set_roms(_f, roms, &err)) {
            _f->name[0] = '\0';
        } else {
            showError("ROMs", err);
        }
        machineMade(audio);
    }

    /* ---- Disks ------------------------------------------------------------ */

    /* Disk > Insert...: a disk (or an archive's) into the drive chosen; a
     * model without the format's drives becomes its model (TR-DOS's formats the Pentagon,
     * DSK the +3). */
    void insertDisk(const char *path, const char *entry)
    {
        CoreError err;
        bool audio = releaseAudio();
        bool ok = front_insert_disk(_f, drive(), path, entry, &err);
        machineMade(audio);
        if (!ok) {
            showError("Insert disk", err);
        }
    }

    void ejectDisk()
    {
        CoreError err;
        if (!front_eject_disk(_f, drive(), &err)) {
            showError("Eject disk", err);
        }
    }

    void saveDisk(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_save_disk(_f, drive(), path, &err)) {
            showError("Save disk as", err);
        }
    }

    void writeProtect()
    {
        Disk *disk = zx_machine_disk(_f->m, drive());
        disk->write_protected = !disk->write_protected;
    }

    void resetDos() { zx_machine_boot_dos(_f->m); }

    /* ---- The tape --------------------------------------------------------- */

    void play()
    {
        if (_f->m->tape.playing) {
            zx_machine_stop_tape(_f->m);
        } else {
            zx_machine_play_tape(_f->m);
        }
    }

    void rewind() { tape_rewind(&_f->m->tape); }

    void eject() { front_eject(_f); }

    /* The block picked is where the tape goes on from, stopped. */
    void browse()
    {
        size_t block;
        if (pickTapeBlock(&_f->m->tape, &block)) {
            zx_machine_stop_tape(_f->m);
            tape_seek(&_f->m->tape, block);
        }
    }

    void detectLoaders() { front_set_detect_loaders(_f, !_f->m->loader.on); }
};

EmuWindow *window_create(Front *front)
{
    return new RideZxWindow(front);              /* its picture is too big for the stack */
}

bool window_check(Front *front)
{
    EmuWindow *app = window_create(front);
    bool ok = app->startHeadless(0, NULL);
    app->stop();
    delete app;
    return ok;
}

int window_run(Front *front)
{
    EmuWindow *app = window_create(front);
    int result = app->run(0, NULL);
    delete app;
    return result;
}
