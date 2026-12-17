/*
 * apps/ride-c64/app/window.cpp - The C64 emulator standalone (D-051): an
 * EmuWindow (the screen, the common commands and the running) with the
 * C64's picture, keyboard and joysticks.
 *
 *   File       Open... (a program, a tape archive, a tape, a disk or a
 *              cartridge, or a ZIP archive of one: the machine switched on
 *              again, the program loaded and run; a tape's or a disk's
 *              first program by LOAD and RUN), Exit
 *   Machine    Capture keyboard (Ctrl+Alt+G), Pause, Reset; Model (C64
 *              (PAL), C64 (NTSC), C64C: switched on at once); Fast load
 *              (from a tape, each block the KERNAL reads or writes at once;
 *              from a disk, LOAD's file at once; the rest at full speed
 *              while the tape is busy or the drive's motor runs, the sound
 *              off then; off: as on the machine)
 *   Tape       New... (a blank tape, its file), Insert... (a .tap, or from a
 *              ZIP archive), Play (PLAY down: the tape turns while the motor
 *              runs), Record (RECORD and PLAY: what the C64 writes goes at
 *              the tape's end), Rewind (PLAY up), Browse... (its files'
 *              blocks: the one picked is where it goes on from, PLAY up),
 *              Save as..., Eject. What is written goes back to the tape's
 *              file when it is taken out, another is put in, or ride-c64
 *              ends.
 *   Cartridge  Insert... (a .crt, or from a ZIP archive: the machine reset),
 *              Freeze (Action Replay's button), Save as..., Eject (reset).
 *              What is written on its flash (EasyFlash) goes back to its
 *              file as a disk's.
 *   Disk       Drive (1541, 1541-II, None: switched on at once), New... (a
 *              blank disk, never formatted, its file), Insert... (a .d64, or
 *              from a ZIP archive), Eject, Save as..., Write protect. What
 *              is written goes back to the disk's file as the tape's.
 *   Options    Sound, Full speed
 *   View       Style, Theme
 *   Status     Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * as data/emulators/ride-c64.json describes them (D-135): here what each does.
 * The title says the program and the model.
 *
 * Keys by position (front_key), as on the C64's keyboard: Escape RUN/STOP,
 * Tab CTRL, Left Ctrl the Commodore key, Page Up RESTORE, the cursor keys
 * (left and up shifted); the keypad joystick 2; Right Ctrl is never the
 * machine's.
 */
#include "ride_c64.h"

#include "emu/window/EmuWindow.h"

#include <string.h>

class RideC64Window : public EmuWindow {
public:
    explicit RideC64Window(Front *front)
        : EmuWindow("ride-c64", &front->o->common, &front->m->sound, &front->audio,
                    front->m->model->cpu_hz, c64_vic_frame_cycles(&front->m->vic), false),
          _f(front)
    {
        memset(_picture, 0, sizeof _picture);
        setInitialSize(100, 44);
        setDebugServer(front->server);
        setInput(front->controllers);
        setOpenable(front_openable);
    }

    virtual bool commandChecked(UICommandId id)
    {
        if (id == UICommandId("tape.play")) {
            return _f->m->tape_pressed && !_f->m->tape_recording;
        }
        if (id == UICommandId("tape.record")) {
            return _f->m->tape_recording;
        }
        if (id == UICommandId("disk.writeProtect")) {
            return hasDisk() && _f->m->drive.disk.write_protected;
        }
        return EmuWindow::commandChecked(id);
    }

protected:
    /* ---- Settings (D-135): the model, the drive, fast load ---- */

    virtual int settingValue(int index)
    {
        if (isSetting(index, C64_SETTING_IDS[C64_SET_FAST_LOAD])) {
            return _f->fast_load ? 1 : 0;
        }
        if (isSetting(index, C64_SETTING_IDS[C64_SET_DRIVE])) {
            return settingValueOf(index, front_drive_id(_f));
        }
        return settingValueOf(index, _f->m->model->id);
    }

    virtual void settingChoose(int index, int value)
    {
        if (isSetting(index, C64_SETTING_IDS[C64_SET_FAST_LOAD])) {
            front_set_fast_load(_f, value != 0);
        } else if (isSetting(index, C64_SETTING_IDS[C64_SET_DRIVE])) {
            chooseDrive(c64_drive_model_find(settingValueId(index, value)));
        } else {
            chooseModel(c64_model_find(settingValueId(index, value)));
        }
    }

    /* ---- Commands (D-135): what each described one does ---- */

    virtual void bindCommands()
    {
        bindFile("file.open", EMU_FILE_ACTION(RideC64Window, open),
                 UI_CONDITION(RideC64Window, notDebugging));
        bindFile("tape.new", EMU_FILE_ACTION(RideC64Window, newTape), NULL);
        bindFile("tape.insert", EMU_FILE_ACTION(RideC64Window, insertTape), NULL);
        bind("tape.play", UI_ACTION(RideC64Window, play), UI_CONDITION(RideC64Window, hasTape));
        bind("tape.record", UI_ACTION(RideC64Window, record),
             UI_CONDITION(RideC64Window, hasTape));
        bind("tape.rewind", UI_ACTION(RideC64Window, rewind),
             UI_CONDITION(RideC64Window, hasTape));
        bind("tape.browse", UI_ACTION(RideC64Window, browse),
             UI_CONDITION(RideC64Window, hasTape));
        bindFile("tape.saveAs", EMU_FILE_ACTION(RideC64Window, saveTape),
                 UI_CONDITION(RideC64Window, hasTape));
        bind("tape.eject", UI_ACTION(RideC64Window, eject), UI_CONDITION(RideC64Window, hasTape));
        bindFile("disk.new", EMU_FILE_ACTION(RideC64Window, newDisk),
                 UI_CONDITION(RideC64Window, hasDrive));
        bindFile("disk.insert", EMU_FILE_ACTION(RideC64Window, insertDisk),
                 UI_CONDITION(RideC64Window, hasDrive));
        bindFile("disk.saveAs", EMU_FILE_ACTION(RideC64Window, saveDisk),
                 UI_CONDITION(RideC64Window, hasDisk));
        bind("disk.eject", UI_ACTION(RideC64Window, ejectDisk),
             UI_CONDITION(RideC64Window, hasDisk));
        bind("disk.writeProtect", UI_ACTION(RideC64Window, writeProtect),
             UI_CONDITION(RideC64Window, hasDisk));
        bindFile("cartridge.insert", EMU_FILE_ACTION(RideC64Window, insertCart), NULL);
        bind("cartridge.freeze", UI_ACTION(RideC64Window, freeze),
             UI_CONDITION(RideC64Window, canFreeze));
        bindFile("cartridge.saveAs", EMU_FILE_ACTION(RideC64Window, saveCart),
                 UI_CONDITION(RideC64Window, hasCart));
        bind("cartridge.eject", UI_ACTION(RideC64Window, ejectCart),
             UI_CONDITION(RideC64Window, hasCart));
    }

    virtual EmuTime machineNow() { return c64_machine_now(_f->m); }

    virtual void machineReset() { c64_machine_reset(_f->m); }

    /* Fast load: a program loading from the tape at full speed. */
    virtual bool machineWantsFullSpeed() { return front_loading(_f); }

    virtual bool machineRun(EmuTime target, int *result)
    {
        CORE_UNUSED(result);
        front_run(_f, target);
        return true;   /* it runs until it is switched off */
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_cstr(out, "ride-c64 - ");
        front_describe(_f, out);
    }

    virtual void machineDraw()
    {
        if (front_picture_due(_f)) {
            UIImage image;
            front_render(_f, _picture, (int)C64_PICTURE_WIDTH);
            image.pixels = _picture;
            image.width = front_picture_width(_f);
            image.height = front_picture_height(_f);
            image.stride = (int)C64_PICTURE_WIDTH;
            view()->setImage(image);
        }
    }

    virtual EmuTime machinePictureAt() { return _f->m->vic.picture_at; }

    virtual void pictureKey(PlatScancode scancode, bool down)
    {
        front_key(_f, (unsigned)scancode, down);
    }

private:
    Front   *_f;
    uint32_t _picture[C64_PICTURE_WIDTH * C64_PICTURE_LINES];

    /* The machine made again (another model): switched on. */
    void chooseModel(const C64Model *model)
    {
        bool audio = releaseAudio();
        front_make_machine(_f, model);
        adoptMachine(&_f->m->sound, _f->m->model->cpu_hz, c64_vic_frame_cycles(&_f->m->vic),
                     audio);
        showTitle();
    }

    /* The machine made again with another drive (or none): switched on. */
    void chooseDrive(const C64DriveModel *drive)
    {
        CoreError err;
        bool audio = releaseAudio(), ok = front_set_drive(_f, drive, &err);
        adoptMachine(&_f->m->sound, _f->m->model->cpu_hz, c64_vic_frame_cycles(&_f->m->vic),
                     audio);
        if (!ok) {
            showError("Drive", err);
        }
    }

    bool hasDrive() { return _f->roms.drive != NULL; }

    bool hasDisk() { return c64_machine_has_disk(_f->m); }

    void newDisk(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_new_disk(_f, path, &err)) {
            showError("New disk", err);
        }
    }

    void insertDisk(const char *path, const char *entry)
    {
        CoreError err;
        if (!front_insert_disk(_f, path, entry, &err)) {
            showError("Insert disk", err);
        }
    }

    void saveDisk(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_save_disk(_f, path, &err)) {
            showError("Save disk as", err);
        }
    }

    void ejectDisk()
    {
        CoreError err;
        if (!front_eject_disk(_f, &err)) {
            showError("Eject disk", err);
        }
    }

    void writeProtect()
    {
        c64_machine_set_write_protect(_f->m, !_f->m->drive.disk.write_protected);
    }

    bool hasCart() { return _f->m->cart.type != NULL; }

    bool canFreeze() { return hasCart() && _f->m->cart.type->freeze != NULL; }

    void insertCart(const char *path, const char *entry)
    {
        CoreError err;
        if (!front_insert_cart(_f, path, entry, &err)) {
            showError("Insert cartridge", err);
        }
        showTitle();
    }

    void saveCart(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_save_cart(_f, path, &err)) {
            showError("Save cartridge as", err);
        }
    }

    void ejectCart()
    {
        CoreError err;
        if (!front_eject_cart(_f, &err)) {
            showError("Eject cartridge", err);
        }
    }

    void freeze() { c64_machine_freeze(_f->m); }

    bool hasTape() { return tape_loaded(&_f->m->tape); }

    void play()
    {
        c64_machine_press_play(_f->m, !_f->m->tape_pressed || _f->m->tape_recording);
    }

    void record()
    {
        if (_f->m->tape_recording) {
            c64_machine_press_play(_f->m, false);
        } else {
            c64_machine_press_record(_f->m);
        }
    }

    void rewind()
    {
        c64_machine_press_play(_f->m, false);
        tape_rewind(&_f->m->tape);
    }

    /* The block picked is where the tape goes on from, PLAY up. */
    void browse()
    {
        size_t block;
        if (pickTapeBlock(&_f->m->tape, &block)) {
            c64_machine_press_play(_f->m, false);
            tape_seek(&_f->m->tape, block);
        }
    }

    void newTape(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_new_tape(_f, path, &err)) {
            showError("New tape", err);
        }
    }

    void insertTape(const char *path, const char *entry)
    {
        CoreError err;
        if (!front_insert_tape(_f, path, entry, &err)) {
            showError("Insert tape", err);
        }
    }

    void saveTape(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_save_tape(_f, path, &err)) {
            showError("Save tape as", err);
        }
    }

    void eject()
    {
        CoreError err;
        if (!front_eject_tape(_f, &err)) {
            showError("Eject tape", err);
        }
    }

    void open(const char *path, const char *entry)
    {
        CoreError err;
        if (!front_open(_f, path, entry, &err)) {
            showError("Open", err);
        }
        showTitle();
    }
};

bool window_check(Front *front)
{
    EmuWindow *app = new RideC64Window(front);
    bool ok = app->startHeadless(0, NULL);
    app->stop();
    delete app;
    return ok;
}

int window_run(Front *front)
{
    EmuWindow *app = new RideC64Window(front);   /* its picture is too big for the stack */
    int result = app->run(0, NULL);
    delete app;
    return result;
}
