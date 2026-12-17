/*
 * apps/ride-md/app/window.cpp - The Mega Drive emulator standalone (D-051):
 * an EmuWindow (the screen, the common commands and the running) with the
 * Mega Drive's picture.
 *
 *   File       Open... (a cartridge or a ZIP archive of one: the machine
 *              switched on again), Exit
 *   Machine    Capture keyboard (Ctrl+Alt+G), Pause, Reset; Model (Genesis
 *              (NTSC), Mega Drive (PAL), Mega Drive (Japan): switched on at
 *              once); Port 1, Port 2 (None, 3-button pad, 6-button pad: at
 *              once)
 *   Cartridge  Insert..., Eject
 *   Options    Sound, Full speed, Input...
 *   View       Style, Theme
 *   Status     Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * as data/emulators/ride-md.json describes them (D-135): here what each
 * does. Each change of the cartridge switches the machine on again; its
 * battery's SRAM is kept when it is taken out (front_flush_save).
 * While a debugger drives the machine, what switches it on again or makes
 * it anew (Open, the cartridge's commands, Model) and Reset and Pause are
 * its.
 * The title says the cartridge, its header's name, and the regions it is
 * for when the model's is not one of them.
 *
 * Keys by position (front_key) to the pads (Options ▸ Input...: by default
 * the arrows, A S D, Q W E, Return and F pad 1; and the gamepads); Right
 * Ctrl is never the machine's.
 *
 * The picture is 320 pixels wide (H32's rows stretched to it when a frame
 * has both) and 2 rows a line in interlace mode 2.
 */
#include "ride_md.h"

#include "emu/window/EmuWindow.h"

#include <string.h>

class RideMdWindow : public EmuWindow {
public:
    explicit RideMdWindow(Front *front)
        : EmuWindow("ride-md", &front->o->common, &front->m->sound, &front->audio,
                    front->m->model->master_hz, md_machine_frame_ticks(front->m), false),
          _f(front)
    {
        memset(_picture, 0, sizeof _picture);
        setInitialSize(100, 44);
        setDebugServer(front->server);
        setInput(front->controllers);
        setOpenable(front_openable);
    }

protected:
    /* ---- Settings (D-135): the model, the ports ---- */

    virtual int settingValue(int index)
    {
        switch (which(index)) {
        case MD_SET_MACHINE: return settingValueOf(index, _f->m->model->id);
        case MD_SET_TMSS:    return _f->tmss;
        case MD_SET_PAD1:    return _f->pad_type[0];
        case MD_SET_PAD2:    return _f->pad_type[1];
        default:             return EmuWindow::settingValue(index);
        }
    }

    virtual void settingChoose(int index, int value)
    {
        switch (which(index)) {
        case MD_SET_MACHINE: chooseModel(md_model_find(settingValueId(index, value))); break;
        case MD_SET_TMSS:
            _f->tmss = value != 0;
            chooseModel(_f->m->model);
            break;
        case MD_SET_PAD1:    front_set_pad_type(_f, 0, (MdPadType)value); break;
        case MD_SET_PAD2:    front_set_pad_type(_f, 1, (MdPadType)value); break;
        default:             EmuWindow::settingChoose(index, value); break;
        }
    }

    /* ---- Commands (D-135): what each described one does ---- */

    virtual void bindCommands()
    {
        bindFile("file.open", EMU_FILE_ACTION(RideMdWindow, open),
                 UI_CONDITION(RideMdWindow, notDebugging));
        bindFile("cartridge.insert", EMU_FILE_ACTION(RideMdWindow, insertCartridge),
                 UI_CONDITION(RideMdWindow, notDebugging));
        bind("cartridge.eject", UI_ACTION(RideMdWindow, eject),
             UI_CONDITION(RideMdWindow, hasCartridge));
    }

    virtual EmuTime machineNow() { return md_machine_now(_f->m); }

    virtual void machineReset() { md_machine_reset(_f->m); }

    virtual bool machineRun(EmuTime target, int *result)
    {
        CORE_UNUSED(result);
        md_machine_run(_f->m, target);
        return true;   /* it runs until it is switched off */
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_cstr(out, "ride-md - ");
        front_describe(_f, out);
    }

    virtual void machineDraw()
    {
        if (front_picture_due(_f)) {
            UIImage image;
            int width = front_picture_width(_f);
            front_render(_f, _picture, width);
            image.pixels = _picture;
            image.width = width;
            image.height = front_picture_height(_f);
            image.stride = width;
            view()->setImage(image);
        }
    }

    virtual EmuTime machinePictureAt() { return md_machine_picture_at(_f->m); }

    /* the monitor's lines: the picture's, two rows each in interlace mode 2 */
    virtual int screenLines()
    {
        int height = front_picture_height(_f);
        return height > 240 ? height / 2 : height;
    }

    virtual void pictureKey(PlatScancode scancode, bool down)
    {
        front_key(_f, (unsigned)scancode, down);
    }

private:
    Front   *_f;

    /* The setting at `index` (MD_SET_*; MD_SETTING_COUNT: the window's own). */
    int which(int index) const
    {
        int k = 0;
        while (k < MD_SETTING_COUNT && !isSetting(index, MD_SETTING_IDS[k])) {
            k++;
        }
        return k;
    }
    uint32_t _picture[MD_PICTURE_WIDTH * MD_PICTURE_HEIGHT];

    /* The cartridge taken out switches the machine on again: not while debugging. */
    bool hasCartridge() { return notDebugging() && _f->m->cart.rom != NULL; }

    /* The machine made again (another model): switched on. */
    void chooseModel(const MdModel *model)
    {
        bool audio = releaseAudio();
        front_make_machine(_f, model);
        adoptMachine(&_f->m->sound, _f->m->model->master_hz, md_machine_frame_ticks(_f->m),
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
    EmuWindow *app = new RideMdWindow(front);
    bool ok = app->startHeadless(0, NULL);
    app->stop();
    delete app;
    return ok;
}

int window_run(Front *front)
{
    EmuWindow *app = new RideMdWindow(front);   /* its picture is too big for the stack */
    int result = app->run(0, NULL);
    delete app;
    return result;
}
