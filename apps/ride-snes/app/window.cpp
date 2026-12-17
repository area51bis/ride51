/*
 * apps/ride-snes/app/window.cpp - The SNES emulator standalone (D-051): an
 * EmuWindow (the screen, the common commands and the running) with the
 * SNES's picture.
 *
 *   File       Open... (a cartridge or a ZIP archive of one: the machine
 *              switched on again), Exit
 *   Machine    Capture keyboard (Ctrl+Alt+G), Pause, Reset; Model (SNES
 *              (NTSC), SNES (PAL): switched on at once)
 *   Cartridge  Insert..., Eject
 *   Options    Sound, Full speed, Input... (the pads)
 *   View       Style, Theme
 *   Status     Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * as data/emulators/ride-snes.json describes them (D-135): here what each
 * does. Each change of the cartridge switches the machine on again, as one
 * must; its battery's SRAM is kept when it is taken out (front_flush_save).
 * While a debugger drives the machine, what switches it on again or makes
 * it anew (Open, the cartridge's commands, Model) and Reset and Pause are
 * its.
 * The title says the cartridge, its map, and the region it is for when it
 * is not the model's.
 *
 * The picture is 512 pixels wide (hi-res's) and 2 rows a line (interlace's).
 *
 * Keys by position (front_key): pad 1 the arrows, C, X, Space, Return, V, D,
 * A and S; pad 2 the keypad; Right Ctrl is never the machine's.
 */
#include "ride_snes.h"

#include "emu/window/EmuWindow.h"

#include <string.h>

class RideSnesWindow : public EmuWindow {
public:
    explicit RideSnesWindow(Front *front)
        : EmuWindow("ride-snes", &front->o->common, &front->m->sound, &front->audio,
                    front->m->model->master_hz, snes_machine_frame_ticks(front->m), false),
          _f(front)
    {
        memset(_picture, 0, sizeof _picture);
        setInitialSize(100, 44);
        setDebugServer(front->server);
        setInput(front->controllers);
        setOpenable(front_openable);
    }

protected:
    /* ---- Settings (D-135): the model ---- */

    virtual int settingValue(int index) { return settingValueOf(index, _f->m->model->id); }

    virtual void settingChoose(int index, int value)
    {
        chooseModel(snes_model_find(settingValueId(index, value)));
    }

    /* ---- Commands (D-135): what each described one does ---- */

    virtual void bindCommands()
    {
        bindFile("file.open", EMU_FILE_ACTION(RideSnesWindow, open),
                 UI_CONDITION(RideSnesWindow, notDebugging));
        bindFile("cartridge.insert", EMU_FILE_ACTION(RideSnesWindow, insertCartridge),
                 UI_CONDITION(RideSnesWindow, notDebugging));
        bind("cartridge.eject", UI_ACTION(RideSnesWindow, eject),
             UI_CONDITION(RideSnesWindow, hasCartridge));
    }

    virtual EmuTime machineNow() { return snes_machine_now(_f->m); }

    virtual void machineReset() { snes_machine_reset(_f->m); }

    virtual bool machineRun(EmuTime target, int *result)
    {
        CORE_UNUSED(result);
        snes_machine_run(_f->m, target);
        return true;   /* it runs until it is switched off */
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_cstr(out, "ride-snes - ");
        front_describe(_f, out);
    }

    virtual void machineDraw()
    {
        if (front_picture_due(_f)) {
            UIImage image;
            front_render(_f, _picture, SNES_PICTURE_WIDTH);
            image.pixels = _picture;
            image.width = SNES_PICTURE_WIDTH;
            image.height = front_picture_height(_f);
            image.stride = SNES_PICTURE_WIDTH;
            view()->setImage(image);
        }
    }

    virtual EmuTime machinePictureAt() { return snes_machine_picture_at(_f->m); }

    /* the monitor's lines: the picture's, each two rows */
    virtual int screenLines() { return front_picture_height(_f) / 2; }

    virtual void pictureKey(PlatScancode scancode, bool down)
    {
        front_key(_f, (unsigned)scancode, down);
    }

private:
    Front   *_f;
    uint32_t _picture[SNES_PICTURE_WIDTH * 2u * SNES_PICTURE_LINES];

    /* The cartridge taken out switches the machine on again: not while debugging. */
    bool hasCartridge() { return notDebugging() && _f->m->cart.rom != NULL; }

    /* The machine made again (another model): switched on. */
    void chooseModel(const SnesModel *model)
    {
        bool audio = releaseAudio();
        front_make_machine(_f, model);
        adoptMachine(&_f->m->sound, _f->m->model->master_hz, snes_machine_frame_ticks(_f->m),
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
    EmuWindow *app = new RideSnesWindow(front);
    bool ok = app->startHeadless(0, NULL);
    app->stop();
    delete app;
    return ok;
}

int window_run(Front *front)
{
    EmuWindow *app = new RideSnesWindow(front);   /* its picture is too big for the stack */
    int result = app->run(0, NULL);
    delete app;
    return result;
}
