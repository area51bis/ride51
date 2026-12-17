/*
 * apps/ride-atari/app/window.cpp - The Atari 8-bit emulator standalone
 * (D-051): an EmuWindow (the screen, the common commands and the running)
 * with the Atari's picture, keyboard and joysticks.
 *
 *   File       Open... (a program, a disk, a tape or a cartridge, or a ZIP
 *              archive of one: the machine switched on again without BASIC,
 *              the program loaded as the OS boots, the disk booted from D1,
 *              the tape booted, the cartridge started), Exit
 *   Machine    Capture keyboard (Ctrl+Alt+G), Pause, Reset; Model (800XL,
 *              130XE, 65XE, XE Game System, 800, 400), Video standard
 *              (PAL, NTSC) and BASIC: switched on at once; Fast load (the
 *              OS's SIO calls for the drives and the recorder at once); Port 1
 *              and Port 2 (a joystick or a pair of paddles)
 *   Disk       Drive (D1-D4: what the rest acts on), New... (a blank single
 *              density disk, its file), Insert... (an .atr, or from a ZIP
 *              archive), Eject, Save as..., Write protect. What is written goes
 *              back to the disk's file when it is taken out, another is put
 *              in, or ride-atari ends.
 *   Tape       New... (a blank tape, its file), Insert... (a .cas, or from
 *              a ZIP archive), Play, Record, Rewind, Save as..., Eject; what
 *              is recorded goes back to the tape's file as a disk's does.
 *   Cartridge  Insert... (a .car or a raw .rom, or from a ZIP archive: the
 *              machine switched on again), Save as... (a CAR file), Eject
 *              (the machine switched on again).
 *   Options    Input..., Sound, Full speed
 *   View       Style, Theme, ..., Shader...
 *   Status     Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * as data/emulators/ride-atari.json describes them (D-135): here what each
 * does. The title says the model and its video standard.
 *
 * Keys by position (front_key), as on the XL's keyboard; F2 Start, F3
 * Select, F4 Option, F5 Reset, F6 Help, F7 and Pause Break; the keypad
 * joystick 1; Right Ctrl is never the machine's.
 */
#include "ride_atari.h"

#include "emu/window/EmuWindow.h"

#include <string.h>

class RideAtariWindow : public EmuWindow {
public:
    explicit RideAtariWindow(Front *front)
        : EmuWindow("ride-atari", &front->o->common, &front->m->sound, &front->audio,
                    front->m->cpu_hz, frameCycles(front), false),
          _f(front),
          _drive(0)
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
            return hasDisk() && disk()->write_protected;
        }
        return EmuWindow::commandChecked(id);
    }

protected:
    /* ---- Settings (D-135) ---- */

    int which(int index) const
    {
        int k = 0;
        while (k < ATARI_SETTING_COUNT && !isSetting(index, ATARI_SETTING_IDS[k])) {
            k++;
        }
        return k;
    }

    virtual int settingValue(int index)
    {
        switch (which(index)) {
        case ATARI_SET_MACHINE:   return settingValueOf(index, _f->m->model->id);
        case ATARI_SET_VIDEO:     return settingValueOf(index, _f->pal ? "pal" : "ntsc");
        case ATARI_SET_BASIC:     return _f->basic ? 1 : 0;
        case ATARI_SET_FAST_LOAD: return _f->fast_load ? 1 : 0;
        case ATARI_SET_PORT1:
        case ATARI_SET_PORT2: {
            bool paddles = _f->paddles[which(index) - ATARI_SET_PORT1];
            return settingValueOf(index, paddles ? "paddles" : "joystick");
        }
        default:                  return (int)_drive;
        }
    }

    virtual void settingChoose(int index, int value)
    {
        switch (which(index)) {
        case ATARI_SET_MACHINE:
            makeMachine(atari_model_find(settingValueId(index, value)), _f->pal);
            break;
        case ATARI_SET_VIDEO:
            makeMachine(_f->m->model, strcmp(settingValueId(index, value), "pal") == 0);
            break;
        case ATARI_SET_BASIC:     front_set_basic(_f, value != 0); break;
        case ATARI_SET_FAST_LOAD: front_set_fast_load(_f, value != 0); break;
        case ATARI_SET_PORT1:
        case ATARI_SET_PORT2:
            front_set_paddles(_f, (unsigned)(which(index) - ATARI_SET_PORT1),
                              strcmp(settingValueId(index, value), "paddles") == 0);
            break;
        default:                  _drive = (unsigned)value; break;
        }
    }

    /* ---- Commands (D-135): what each described one does ---- */

    virtual void bindCommands()
    {
        bindFile("file.open", EMU_FILE_ACTION(RideAtariWindow, open), NULL);
        bindFile("disk.new", EMU_FILE_ACTION(RideAtariWindow, newDisk), NULL);
        bindFile("disk.insert", EMU_FILE_ACTION(RideAtariWindow, insertDisk), NULL);
        bind("disk.eject", UI_ACTION(RideAtariWindow, ejectDisk),
             UI_CONDITION(RideAtariWindow, hasDisk));
        bindFile("disk.saveAs", EMU_FILE_ACTION(RideAtariWindow, saveDisk),
                 UI_CONDITION(RideAtariWindow, hasDisk));
        bind("disk.writeProtect", UI_ACTION(RideAtariWindow, writeProtect),
             UI_CONDITION(RideAtariWindow, hasDisk));
        bindFile("tape.new", EMU_FILE_ACTION(RideAtariWindow, newTape), NULL);
        bindFile("tape.insert", EMU_FILE_ACTION(RideAtariWindow, insertTape), NULL);
        bind("tape.play", UI_ACTION(RideAtariWindow, play),
             UI_CONDITION(RideAtariWindow, hasTape));
        bind("tape.record", UI_ACTION(RideAtariWindow, record),
             UI_CONDITION(RideAtariWindow, hasTape));
        bind("tape.rewind", UI_ACTION(RideAtariWindow, rewind),
             UI_CONDITION(RideAtariWindow, hasTape));
        bindFile("tape.saveAs", EMU_FILE_ACTION(RideAtariWindow, saveTape),
                 UI_CONDITION(RideAtariWindow, hasTape));
        bind("tape.eject", UI_ACTION(RideAtariWindow, ejectTape),
             UI_CONDITION(RideAtariWindow, hasTape));
        bindFile("cartridge.insert", EMU_FILE_ACTION(RideAtariWindow, insertCart), NULL);
        bindFile("cartridge.saveAs", EMU_FILE_ACTION(RideAtariWindow, saveCart),
                 UI_CONDITION(RideAtariWindow, hasCart));
        bind("cartridge.eject", UI_ACTION(RideAtariWindow, ejectCart),
             UI_CONDITION(RideAtariWindow, hasCart));
    }

    virtual EmuTime machineNow() { return atari_machine_now(_f->m); }

    virtual void machineReset() { atari_machine_reset_key(_f->m); }

    virtual bool machineRun(EmuTime target, int *result)
    {
        CORE_UNUSED(result);
        front_run(_f, target);
        return true;   /* it runs until it is switched off */
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_cstr(out, "ride-atari - ");
        front_describe(_f, out);
    }

    virtual void machineDraw()
    {
        if (front_picture_due(_f)) {
            UIImage image;
            front_render(_f, _picture, (int)ATARI_GTIA_W);
            image.pixels = _picture;
            image.width = (int)ATARI_GTIA_W;
            image.height = (int)ATARI_GTIA_H;
            image.stride = (int)ATARI_GTIA_W;
            front_aspect(_f, &image.aspectW, &image.aspectH);
            view()->setImage(image);
        }
    }

    virtual EmuTime machinePictureAt() { return _f->m->antic.picture_at; }

    virtual void pictureKey(PlatScancode scancode, bool down)
    {
        front_key(_f, (unsigned)scancode, down);
    }

private:
    Front   *_f;
    unsigned _drive;     /* the drive Disk's commands act on */
    uint32_t _picture[ATARI_GTIA_W * ATARI_GTIA_H];

    AtariDisk *disk() { return atari_sio_disk(&_f->m->sio, _drive); }

    bool hasDisk() { return disk() != NULL; }

    void open(const char *path, const char *entry)
    {
        CoreError err;
        if (!front_open(_f, path, entry, &err)) {
            showError("Open", err);
        }
        showTitle();
    }

    void newDisk(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_new_disk(_f, _drive, path, &err)) {
            showError("New disk", err);
        }
    }

    void insertDisk(const char *path, const char *entry)
    {
        CoreError err;
        if (!front_insert_disk(_f, _drive, path, entry, &err)) {
            showError("Insert disk", err);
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

    void ejectDisk()
    {
        CoreError err;
        if (!front_eject_disk(_f, _drive, &err)) {
            showError("Eject disk", err);
        }
    }

    void writeProtect() { disk()->write_protected = !disk()->write_protected; }

    bool hasTape() { return _f->m->tape_loaded; }

    bool hasCart() { return _f->m->cart.type != NULL; }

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
        front_eject_cart(_f);
        showTitle();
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

    void play()
    {
        atari_machine_press_play(_f->m, !_f->m->tape_pressed || _f->m->tape_recording);
    }

    void record()
    {
        if (_f->m->tape_recording) {
            atari_machine_press_play(_f->m, false);
        } else {
            atari_machine_press_record(_f->m);
        }
    }

    void rewind()
    {
        atari_machine_press_play(_f->m, false);
        atari_cas_rewind(&_f->m->tape);
    }

    void saveTape(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_save_tape(_f, path, &err)) {
            showError("Save tape as", err);
        }
    }

    void ejectTape()
    {
        CoreError err;
        if (!front_eject_tape(_f, &err)) {
            showError("Eject tape", err);
        }
    }

    static uint64_t frameCycles(const Front *f)
    {
        return (uint64_t)f->m->antic.lines * ATARI_LINE_CYCLES;
    }

    /* The machine made again (another model or standard): switched on. */
    void makeMachine(const AtariModel *model, bool pal)
    {
        CoreError err;
        bool audio = releaseAudio(), ok = front_make_machine(_f, model, pal, &err);
        adoptMachine(&_f->m->sound, _f->m->cpu_hz, frameCycles(_f), audio);
        showTitle();
        if (!ok) {
            showError("Model", err);
        }
    }
};

bool window_check(Front *front)
{
    EmuWindow *app = new RideAtariWindow(front);
    bool ok = app->startHeadless(0, NULL);
    app->stop();
    delete app;
    return ok;
}

int window_run(Front *front)
{
    EmuWindow *app = new RideAtariWindow(front);   /* its picture is too big for the stack */
    int result = app->run(0, NULL);
    delete app;
    return result;
}
