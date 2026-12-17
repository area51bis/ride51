/*
 * apps/ride-nes/app/window.cpp - The NES emulator standalone (D-051): an
 * EmuWindow (the screen, the common commands and the running) with the
 * NES's picture and pads.
 *
 *   File       Open... (a cartridge, a disk, or a ZIP archive of one: the
 *              machine switched on again), Exit
 *   Machine    Capture keyboard (Ctrl+Alt+G), Pause, Reset; Model (NES
 *              (NTSC), NES (PAL), Famicom, Dendy: switched on at once)
 *   Cartridge  Insert..., Eject
 *   Disk       Disk 1 Side A ... Disk 2 Side B (the side in the FDS's
 *              drive, as a person changes it: the disk out a while first),
 *              Switch side, Eject (a disk's only)
 *   Options    Sound, Full speed
 *   View       Style, Theme
 *   Status     Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * as data/emulators/ride-nes.json describes them (D-135): here what each does.
 * Each change of the cartridge switches the machine on again, as one
 * must; its battery RAM or disk is kept when it is taken out (front_flush_save).
 * While a debugger drives the machine, what switches it on again or makes
 * it anew (Open, the cartridge's commands, Model) and Reset and Pause are
 * its.
 * The title says the cartridge, its mapper, and the region it is for when
 * it is not the model's.
 *
 * Keys by position (front_key): pad 1 the arrows, X, Z, Right Shift and Return;
 * pad 2 the keypad; M the Famicom's microphone; Right Ctrl is never the
 * machine's.
 */
#include "ride_nes.h"

#include "emu/nes/nes_fds.h"
#include "emu/window/EmuWindow.h"

#include <string.h>

class RideNesWindow : public EmuWindow {
public:
    explicit RideNesWindow(Front *front)
        : EmuWindow("ride-nes", &front->o->common, &front->m->sound, &front->audio,
                    front->m->model->master_hz, nes_machine_frame_ticks(front->m), false),
          _f(front)
    {
        memset(_picture, 0, sizeof _picture);
        setInitialSize(100, 44);
        setDebugServer(front->server);
        setInput(front->controllers);
        setOpenable(front_openable);
    }

protected:
    /* ---- Settings (D-135): the model, the disk's side ---- */

    virtual int settingValue(int index)
    {
        if (isSetting(index, NES_SETTING_IDS[NES_SET_MACHINE])) {
            return settingValueOf(index, _f->m->model->id);
        }
        return hasDisk() ? nes_fds_side(&_f->m->cart) : -1;
    }

    virtual void settingChoose(int index, int value)
    {
        if (isSetting(index, NES_SETTING_IDS[NES_SET_MACHINE])) {
            chooseModel(nes_model_find(settingValueId(index, value)));
        } else {
            nes_machine_insert_side(_f->m, value);
        }
    }

    /* the model while not debugging (it makes the machine anew); a disk's sides */
    virtual bool settingValueEnabled(int index, int value)
    {
        if (isSetting(index, NES_SETTING_IDS[NES_SET_SIDE])) {
            return hasDisk() && (unsigned)value < nes_fds_sides(&_f->m->cart);
        }
        return EmuWindow::settingValueEnabled(index, value);
    }

    /* ---- Commands (D-135): what each described one does ---- */

    virtual void bindCommands()
    {
        bindFile("file.open", EMU_FILE_ACTION(RideNesWindow, open),
                 UI_CONDITION(RideNesWindow, notDebugging));
        bindFile("cartridge.insert", EMU_FILE_ACTION(RideNesWindow, insertCartridge),
                 UI_CONDITION(RideNesWindow, notDebugging));
        bind("cartridge.eject", UI_ACTION(RideNesWindow, eject),
             UI_CONDITION(RideNesWindow, hasCartridge));
        bind("disk.switchSide", UI_ACTION(RideNesWindow, switchSide),
             UI_CONDITION(RideNesWindow, hasDisk));
        bind("disk.eject", UI_ACTION(RideNesWindow, ejectDisk),
             UI_CONDITION(RideNesWindow, hasDisk));
    }

    virtual EmuTime machineNow() { return nes_machine_now(_f->m); }

    virtual void machineReset() { nes_machine_reset(_f->m); }

    virtual bool machineRun(EmuTime target, int *result)
    {
        CORE_UNUSED(result);
        nes_machine_run(_f->m, target);
        return true;   /* it runs until it is switched off */
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_cstr(out, "ride-nes - ");
        front_describe(_f, out);
    }

    virtual void machineDraw()
    {
        if (front_picture_due(_f)) {
            UIImage image;
            front_render(_f, _picture, NES_PICTURE_WIDTH);
            image.pixels = _picture;
            image.width = NES_PICTURE_WIDTH;
            image.height = NES_PICTURE_HEIGHT;
            image.stride = NES_PICTURE_WIDTH;
            view()->setImage(image);
        }
    }

    virtual EmuTime machinePictureAt() { return nes_machine_picture_at(_f->m); }

    virtual void pictureKey(PlatScancode scancode, bool down)
    {
        front_key(_f, (unsigned)scancode, down);
    }

private:
    Front   *_f;
    uint32_t _picture[NES_PICTURE_WIDTH * NES_PICTURE_HEIGHT];

    /* The cartridge taken out switches the machine on again: not while debugging. */
    bool hasCartridge() { return notDebugging() && nes_machine_cart(_f->m) != NULL; }

    /* A disk in the FDS's drive (the RAM adapter in). */
    bool hasDisk()
    {
        return nes_machine_cart(_f->m) != NULL && _f->m->cart.disk.raw != NULL;
    }

    void ejectDisk() { nes_machine_insert_side(_f->m, -1); }

    /* The other side of the disk in (the first if none is). */
    void switchSide()
    {
        int side = nes_fds_side(&_f->m->cart);
        if (side < 0 || (unsigned)(side ^ 1) < nes_fds_sides(&_f->m->cart)) {
            nes_machine_insert_side(_f->m, side < 0 ? 0 : side ^ 1);
        }
    }

    /* The machine made again (another model): switched on. */
    void chooseModel(const NesModel *model)
    {
        bool audio = releaseAudio();
        front_make_machine(_f, model);
        adoptMachine(&_f->m->sound, _f->m->model->master_hz, nes_machine_frame_ticks(_f->m),
                     audio);
        showTitle();
    }

    /* ---- Files ------------------------------------------------------------ */

    void openAs(const char *title, const char *path, const char *entry)
    {
        CoreError err;
        if (!front_open(_f, path, entry, &err)) {
            showError(title, err);
        }
        showTitle();
    }

    void open(const char *path, const char *entry) { openAs("Open", path, entry); }
    void insertCartridge(const char *path, const char *entry)
    {
        openAs("Insert cartridge", path, entry);
    }

    void eject()
    {
        CoreError err;
        if (!front_eject(_f, &err)) {
            showError("Eject", err);
        }
        showTitle();
    }
};

bool window_check(Front *front)
{
    EmuWindow *app = new RideNesWindow(front);
    bool ok = app->startHeadless(0, NULL);
    app->stop();
    delete app;
    return ok;
}

int window_run(Front *front)
{
    EmuWindow *app = new RideNesWindow(front);   /* its picture is too big for the stack */
    int result = app->run(0, NULL);
    delete app;
    return result;
}
