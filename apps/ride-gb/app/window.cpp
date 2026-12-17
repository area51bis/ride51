/*
 * apps/ride-gb/app/window.cpp - The Game Boy emulator standalone (D-051): an
 * EmuWindow (the screen, the common commands and the running) with the Game
 * Boy's picture.
 *
 *   File       Open... (a cartridge or a ZIP archive of one: the machine
 *              switched on again), Exit
 *   Machine    Capture keyboard (Ctrl+Alt+G), Pause, Reset; Model
 *              (Game Boy, Game Boy Pocket, Game Boy Color: switched on at once)
 *   Cartridge  Insert..., Eject
 *   Options    Sound, Full speed, Input...
 *   View       Style, Theme
 *   Status     Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * as data/emulators/ride-gb.json describes them (D-135): here what each
 * does. Each change of the cartridge switches the machine on again; its
 * battery RAM is kept when it is taken out (front_flush_save). The title
 * says the cartridge, its header's title and its MBC.
 *
 * Keys by position (front_key) to the pad (Options ▸ Input...: by default
 * the arrows, X A, Z B, Backspace Select, Return Start; and the first
 * gamepad); Right Ctrl is never the machine's.
 */
#include "ride_gb.h"

#include "emu/window/EmuWindow.h"

#include <string.h>

class RideGbWindow : public EmuWindow {
public:
    explicit RideGbWindow(Front *front)
        : EmuWindow("ride-gb", &front->o->common, &front->m->sound, &front->audio, GB_DOTS_HZ,
                    GB_FRAME_DOTS, false),
          _f(front)
    {
        memset(_picture, 0, sizeof _picture);
        setInitialSize(80, 40);    /* the picture four times, and the bars */
        setInput(front->controllers);
        setOpenable(front_openable);
    }

protected:
    /* ---- Settings (D-135): the model ---- */

    virtual int settingValue(int index)
    {
        if (isSetting(index, GB_SETTING_IDS[GB_SET_MACHINE])) {
            return settingValueOf(index, _f->m->model->id);
        }
        return EmuWindow::settingValue(index);
    }

    virtual void settingChoose(int index, int value)
    {
        if (isSetting(index, GB_SETTING_IDS[GB_SET_MACHINE])) {
            chooseModel(gb_model_find(settingValueId(index, value)));
        } else {
            EmuWindow::settingChoose(index, value);
        }
    }

    /* ---- Commands (D-135): what each described one does ---- */

    virtual void bindCommands()
    {
        bindFile("file.open", EMU_FILE_ACTION(RideGbWindow, open), NULL);
        bindFile("cartridge.insert", EMU_FILE_ACTION(RideGbWindow, insertCartridge), NULL);
        bind("cartridge.eject", UI_ACTION(RideGbWindow, eject),
             UI_CONDITION(RideGbWindow, hasCartridge));
    }

    virtual EmuTime machineNow() { return gb_machine_now(_f->m); }

    /* the Game Boy has no reset button: switched off and on, the cartridge's RAM kept */
    virtual void machineReset() { gb_machine_power_on(_f->m); }

    virtual bool machineRun(EmuTime target, int *result)
    {
        CORE_UNUSED(result);
        gb_machine_run(_f->m, target);
        return true;   /* it runs until it is switched off */
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_cstr(out, "ride-gb - ");
        front_describe(_f, out);
    }

    virtual void machineDraw()
    {
        if (front_picture_due(_f)) {
            UIImage image;
            front_render(_f, _picture, GB_SCREEN_W);
            image.pixels = _picture;
            image.width = GB_SCREEN_W;
            image.height = GB_SCREEN_H;
            image.stride = GB_SCREEN_W;
            view()->setImage(image);
        }
    }

    virtual EmuTime machinePictureAt() { return gb_machine_picture_at(_f->m); }

    virtual int screenLines() { return GB_SCREEN_H; }

    virtual void pictureKey(PlatScancode scancode, bool down)
    {
        front_key(_f, (unsigned)scancode, down);
    }

private:
    Front   *_f;
    uint32_t _picture[GB_SCREEN_W * GB_SCREEN_H];

    bool hasCartridge() { return gb_machine_cart(_f->m) != NULL; }

    /* The machine made again (another model): switched on. */
    void chooseModel(const GbModel *model)
    {
        bool audio = releaseAudio();
        front_make_machine(_f, model);
        adoptMachine(&_f->m->sound, GB_DOTS_HZ, GB_FRAME_DOTS, audio);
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
    EmuWindow *app = new RideGbWindow(front);
    bool ok = app->startHeadless(0, NULL);
    app->stop();
    delete app;
    return ok;
}

int window_run(Front *front)
{
    EmuWindow *app = new RideGbWindow(front);
    int result = app->run(0, NULL);
    delete app;
    return result;
}
