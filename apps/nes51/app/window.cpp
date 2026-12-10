/*
 * apps/nes51/app/window.cpp - The NES emulator standalone (D-051): an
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
#include "nes51.h"

#include "core/path.h"
#include "emu/nes/nes_fds.h"
#include "emu/window/EmuWindow.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIMenuBar.h"

#include <string.h>

class Nes51Window : public EmuWindow {
public:
    explicit Nes51Window(Front *front)
        : EmuWindow("nes51", &front->o->common, &front->m->sound, &front->audio,
                    front->m->model->master_hz, nes_machine_frame_ticks(front->m), false),
          _f(front)
    {
        memset(_picture, 0, sizeof _picture);
        setInitialSize(100, 44);
        setDebugServer(front->server);
        setInput(front->controllers);
    }

    virtual bool commandChecked(UICommandId id)
    {
        const Choice *c = findChoice(id, MODELS, CORE_ARRAY_COUNT(MODELS));
        if (c != NULL) {
            return _f->m->model == nes_model_at((unsigned)c->value);
        }
        c = findChoice(id, SIDES, CORE_ARRAY_COUNT(SIDES));
        if (c != NULL) {
            return hasDisk() && nes_fds_side(&_f->m->cart) == (int)c->value;
        }
        return EmuWindow::commandChecked(id);
    }

    /* The model, while not debugging (it makes the machine anew); a disk's sides. */
    virtual bool commandEnabled(UICommandId id)
    {
        const Choice *c = findChoice(id, SIDES, CORE_ARRAY_COUNT(SIDES));
        if (findChoice(id, MODELS, CORE_ARRAY_COUNT(MODELS)) != NULL) {
            return notDebugging();
        }
        if (c != NULL) {
            return hasDisk() && (unsigned)c->value < nes_fds_sides(&_f->m->cart);
        }
        return EmuWindow::commandEnabled(id);
    }

protected:
    virtual EmuTime machineNow() { return nes_machine_now(_f->m); }

    virtual void machineReset() { nes_machine_reset(_f->m); }

    virtual bool machineRun(EmuTime target, int *result)
    {
        CORE_UNUSED(result);
        nes_machine_run(_f->m, target);
        return true;   /* it runs until it is switched off */
    }

    virtual void buildInterface()
    {
        UIMenuBar *bar = new UIMenuBar(&commands());
        UIMenu *file = new UIMenu("&File");
        UIMenu *machine = new UIMenu("&Machine");
        UIMenu *cartridge = new UIMenu("&Cartridge");
        UIMenu *disk = choiceMenu("&Disk", SIDES, CORE_ARRAY_COUNT(SIDES));
        addCommand("file.open", "&Open...", UIShortcut(), UI_ACTION(Nes51Window, open),
                   UI_CONDITION(Nes51Window, notDebugging));
        addCommand("cartridge.insert", "&Insert...", UIShortcut(),
                   UI_ACTION(Nes51Window, insertCartridge),
                   UI_CONDITION(Nes51Window, notDebugging));
        addCommand("cartridge.eject", "&Eject", UIShortcut(), UI_ACTION(Nes51Window, eject),
                   UI_CONDITION(Nes51Window, hasCartridge));
        addCommand("disk.switchSide", "&Switch side", UIShortcut(),
                   UI_ACTION(Nes51Window, switchSide), UI_CONDITION(Nes51Window, hasDisk));
        addCommand("disk.eject", "&Eject", UIShortcut(), UI_ACTION(Nes51Window, ejectDisk),
                   UI_CONDITION(Nes51Window, hasDisk));
        file->addCommand("file.open");
        file->addSeparator();
        file->addCommand("app.exit");
        addMachineItems(machine);
        machine->addSeparator();
        machine->addSubmenu(choiceMenu("M&odel", MODELS, CORE_ARRAY_COUNT(MODELS)));
        cartridge->addCommand("cartridge.insert");
        cartridge->addCommand("cartridge.eject");
        disk->addSeparator();
        disk->addCommand("disk.switchSide");
        disk->addCommand("disk.eject");
        bar->addMenu(file);
        bar->addMenu(machine);
        bar->addMenu(cartridge);
        bar->addMenu(disk);
        bar->addMenu(createOptionsMenu());
        bar->addMenu(createViewMenu());
        setBars(bar, createStatusBar());
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_cstr(out, "nes51 - ");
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
    static const Choice MODELS[4];
    static const Choice SIDES[4];

    Front   *_f;
    uint32_t _picture[NES_PICTURE_WIDTH * NES_PICTURE_HEIGHT];

    /* The cartridge taken out switches the machine on again: not while debugging. */
    bool hasCartridge() { return notDebugging() && nes_machine_cart(_f->m) != NULL; }

    /* A disk in the FDS's drive (the RAM adapter in). */
    bool hasDisk()
    {
        return nes_machine_cart(_f->m) != NULL && _f->m->cart.disk.raw != NULL;
    }

    void insertSide(int side) { nes_machine_insert_side(_f->m, side); }
    void side1a() { insertSide(0); }
    void side1b() { insertSide(1); }
    void side2a() { insertSide(2); }
    void side2b() { insertSide(3); }
    void ejectDisk() { insertSide(-1); }

    /* The other side of the disk in (the first if none is). */
    void switchSide()
    {
        int side = nes_fds_side(&_f->m->cart);
        if (side < 0 || (unsigned)(side ^ 1) < nes_fds_sides(&_f->m->cart)) {
            insertSide(side < 0 ? 0 : side ^ 1);
        }
    }

    /* The machine made again (another model): switched on. */
    void chooseModel(unsigned index)
    {
        bool audio;
        if (nes_model_at(index) == _f->m->model) {
            return;
        }
        audio = releaseAudio();
        front_make_machine(_f, nes_model_at(index));
        adoptMachine(&_f->m->sound, _f->m->model->master_hz, nes_machine_frame_ticks(_f->m),
                     audio);
        showTitle();
    }

    void ntsc() { chooseModel(0); }
    void pal() { chooseModel(1); }
    void famicom() { chooseModel(2); }
    void dendy() { chooseModel(3); }

    /* ---- Files ------------------------------------------------------------ */

    /* A ROM chosen, a ZIP archive's entry picked, opened. */
    void openAs(const char *title)
    {
        UIFileDialog dialog(UIFileDialog::MODE_OPEN, title);
        UIString path, entry;
        CoreError err;
        bool ok, zip;
        dialog.addFilter("ROMs, disks and ZIP archives", "*.nes;*.fds;*.zip");
        dialog.addFilter("All files", "*");
        hold(true);
        ok = dialog.exec(root()) == UI_COMMAND_OK;
        hold(false);
        if (!ok) {
            return;
        }
        path = dialog.path();
        zip = core_path_match(CORE_STR_LIT("*.zip"), core_str_from_cstr(path.cStr()), true);
        if (zip && !pickInArchive(title, path.cStr(), front_openable, &entry)) {
            return;
        }
        if (!front_open(_f, path.cStr(), zip ? entry.cStr() : NULL, &err)) {
            showError(title, err);
        }
        showTitle();
    }

    void open() { openAs("Open"); }
    void insertCartridge() { openAs("Insert cartridge"); }

    void eject()
    {
        CoreError err;
        if (!front_eject(_f, &err)) {
            showError("Eject", err);
        }
        showTitle();
    }
};

const EmuWindow::Choice Nes51Window::MODELS[4] = {
    { "machine.modelNtsc", "&NES (NTSC)", 0, UI_ACTION(Nes51Window, ntsc) },
    { "machine.modelPal", "NES (&PAL)", 1, UI_ACTION(Nes51Window, pal) },
    { "machine.modelFamicom", "&Famicom", 2, UI_ACTION(Nes51Window, famicom) },
    { "machine.modelDendy", "&Dendy", 3, UI_ACTION(Nes51Window, dendy) },
};

const EmuWindow::Choice Nes51Window::SIDES[4] = {
    { "disk.side1A", "Disk &1 Side A", 0, UI_ACTION(Nes51Window, side1a) },
    { "disk.side1B", "Disk 1 Side &B", 1, UI_ACTION(Nes51Window, side1b) },
    { "disk.side2A", "Disk &2 Side A", 2, UI_ACTION(Nes51Window, side2a) },
    { "disk.side2B", "Disk 2 Side B", 3, UI_ACTION(Nes51Window, side2b) },
};

int window_run(Front *front)
{
    EmuWindow *app = new Nes51Window(front);   /* its picture is too big for the stack */
    int result = app->run(0, NULL);
    delete app;
    return result;
}
