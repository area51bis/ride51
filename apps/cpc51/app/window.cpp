/*
 * apps/cpc51/app/window.cpp - The CPC emulator standalone (D-051): an
 * EmuWindow (the screen, the common commands and the running) with the
 * CPC's picture and keyboard.
 *
 *   File      Open... (a snapshot, a tape or a disk, or a ZIP archive of them:
 *             its only one, or the one picked), Save snapshot..., Exit
 *   Machine   Capture keyboard (Ctrl+Alt+G), Pause, Reset; Model (Amstrad
 *             CPC 464, 6128: switched on at once), CRTC (types 0-4: the
 *             machine switched on again with it)
 *   Tape      Play (PLAY down: the tape turns while the motor runs), Rewind,
 *             Browse... (the blocks: the one picked is where it goes on
 *             from), Eject; Fast load (each record the firmware reads at
 *             once, the rest at full speed while it loads; off: as on the
 *             machine). Open puts a tape in with PLAY down; RUN" (|TAPE
 *             first on the 6128) loads it.
 *   Disk      Drive (A, B), Insert... (a .dsk, or from a ZIP archive; on a 464
 *             the 6128 is made),
 *             Eject, Save as..., Write protect. A disk's changes are
 *             written back to its file when it is ejected or cpc51 ends.
 *   Options   Sound, Full speed; Monitor (Color CTM644, Green GT65)
 *   View      Style, Theme
 *   Status    Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * While a debugger drives the machine, Open, Model, CRTC, Reset and Pause
 * are its, and a disk goes in only on the 6128.
 *
 * The picture is the monitor's (768 x 560: a row a half line); it is
 * drawn again after each complete picture.
 *
 * Keys by position (front_key); Right Ctrl is never the CPC's.
 */
#include "cpc51.h"

#include "core/path.h"
#include "emu/window/EmuWindow.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIMenuBar.h"
#include "ui/widgets/UIMessageBox.h"
#include "ui/widgets/UIPickDialog.h"

#include <string.h>

class Cpc51Window : public EmuWindow {
public:
    explicit Cpc51Window(Front *front)
        : EmuWindow("cpc51", &front->o->common, &front->m->sound, &front->audio, CPC_CPU_HZ,
                    CPC_FRAME_TSTATES, false),
          _f(front), _drive(0)
    {
        memset(_picture, 0, sizeof _picture);
        setInitialSize(100, 40);
        setDebugServer(front->server);
    }

    virtual bool commandChecked(UICommandId id)
    {
        const Choice *c;
        if ((c = findChoice(id, MODELS, CORE_ARRAY_COUNT(MODELS))) != NULL) {
            return _f->m->model == cpc_model_at((unsigned)c->value);
        }
        if ((c = findChoice(id, CRTCS, CORE_ARRAY_COUNT(CRTCS))) != NULL) {
            return _f->crtc == (unsigned)c->value;
        }
        if ((c = findChoice(id, MONITORS, CORE_ARRAY_COUNT(MONITORS))) != NULL) {
            return _f->green == (c->value != 0);
        }
        if (id == UICommandId("tape.play")) {
            return _f->m->tape_pressed;
        }
        if (id == UICommandId("tape.fastLoad")) {
            return _f->tape_traps;
        }
        if (id == UICommandId("disk.writeProtect")) {
            return hasDisk() && cpc_machine_disk(_f->m, _drive)->write_protected;
        }
        if ((c = findChoice(id, DRIVES, CORE_ARRAY_COUNT(DRIVES))) != NULL) {
            return _drive == (unsigned)c->value;
        }
        return EmuWindow::commandChecked(id);
    }

    /* The model and the CRTC, while not debugging (they make the machine again). */
    virtual bool commandEnabled(UICommandId id)
    {
        if (findChoice(id, MODELS, CORE_ARRAY_COUNT(MODELS)) != NULL ||
            findChoice(id, CRTCS, CORE_ARRAY_COUNT(CRTCS)) != NULL) {
            return notDebugging();
        }
        return EmuWindow::commandEnabled(id);
    }

protected:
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

    virtual void buildInterface()
    {
        UIMenuBar *bar = new UIMenuBar(&commands());
        UIMenu *file = new UIMenu("&File");
        UIMenu *machine = new UIMenu("&Machine");
        UIMenu *tape = new UIMenu("&Tape");
        UIMenu *disk = new UIMenu("&Disk");
        addCommand("disk.insert", "&Insert...", UIShortcut(), UI_ACTION(Cpc51Window, insertDisk),
                   UI_CONDITION(Cpc51Window, canInsert));
        addCommand("disk.eject", "&Eject", UIShortcut(), UI_ACTION(Cpc51Window, ejectDisk),
                   UI_CONDITION(Cpc51Window, hasDisk));
        addCommand("disk.saveAs", "&Save as...", UIShortcut(), UI_ACTION(Cpc51Window, saveDisk),
                   UI_CONDITION(Cpc51Window, hasDisk));
        addCommand("disk.writeProtect", "&Write protect", UIShortcut(),
                   UI_ACTION(Cpc51Window, writeProtect), UI_CONDITION(Cpc51Window, hasDisk));
        addCommand("file.open", "&Open...", UIShortcut(), UI_ACTION(Cpc51Window, open),
                   UI_CONDITION(Cpc51Window, notDebugging));
        addCommand("file.saveSnapshot", "&Save snapshot...", UIShortcut(),
                   UI_ACTION(Cpc51Window, saveSnapshot));
        addCommand("tape.play", "&Play", UIShortcut(), UI_ACTION(Cpc51Window, play),
                   UI_CONDITION(Cpc51Window, hasTape));
        addCommand("tape.rewind", "&Rewind", UIShortcut(), UI_ACTION(Cpc51Window, rewind),
                   UI_CONDITION(Cpc51Window, hasTape));
        addCommand("tape.browse", "&Browse...", UIShortcut(), UI_ACTION(Cpc51Window, browse),
                   UI_CONDITION(Cpc51Window, hasTape));
        addCommand("tape.eject", "&Eject", UIShortcut(), UI_ACTION(Cpc51Window, eject),
                   UI_CONDITION(Cpc51Window, hasTape));
        addCommand("tape.fastLoad", "&Fast load", UIShortcut(),
                   UI_ACTION(Cpc51Window, fastLoad));
        file->addCommand("file.open");
        file->addCommand("file.saveSnapshot");
        file->addSeparator();
        file->addCommand("app.exit");
        tape->addCommand("tape.play");
        tape->addCommand("tape.rewind");
        tape->addCommand("tape.browse");
        tape->addCommand("tape.eject");
        tape->addSeparator();
        tape->addCommand("tape.fastLoad");
        disk->addSubmenu(choiceMenu("&Drive", DRIVES, CORE_ARRAY_COUNT(DRIVES)));
        disk->addSeparator();
        disk->addCommand("disk.insert");
        disk->addCommand("disk.eject");
        disk->addCommand("disk.saveAs");
        disk->addSeparator();
        disk->addCommand("disk.writeProtect");
        addMachineItems(machine);
        machine->addSeparator();
        machine->addSubmenu(choiceMenu("M&odel", MODELS, CORE_ARRAY_COUNT(MODELS)));
        machine->addSubmenu(choiceMenu("&CRTC", CRTCS, CORE_ARRAY_COUNT(CRTCS)));
        bar->addMenu(file);
        bar->addMenu(machine);
        bar->addMenu(tape);
        bar->addMenu(disk);
        UIMenu *options = createOptionsMenu();
        options->addSeparator();
        options->addSubmenu(choiceMenu("&Monitor", MONITORS, CORE_ARRAY_COUNT(MONITORS)));
        bar->addMenu(options);
        bar->addMenu(createViewMenu());
        setBars(bar, createStatusBar());
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_fmt(out, "cpc51 - %s",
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
    static const Choice MODELS[2];
    static const Choice CRTCS[CPC_CRTC_TYPES];
    static const Choice MONITORS[2];
    static const Choice DRIVES[CPC_DRIVES];

    Front   *_f;
    unsigned _drive;      /* the drive Disk's commands act on */
    uint32_t _picture[CPC_PICTURE_WIDTH * FRONT_PICTURE_HEIGHT];

    bool notDebugging() { return _f->server == NULL; }
    /* a disk on a 464 makes the 6128: not while debugging */
    bool canInsert() { return notDebugging() || cpc_machine_has_disks(_f->m); }

    /* The machine made again (another model, another CRTC): switched on. */
    void remake(const CpcModel *model)
    {
        CoreError err;
        bool audio = releaseAudio();
        if (!front_make_machine(_f, model, &err)) {
            messageBox("Model", err.message, UI_MESSAGE_OK);
        }
        adoptMachine(&_f->m->sound, CPC_CPU_HZ, CPC_FRAME_TSTATES, audio);
        showTitle();
    }

    void chooseModel(unsigned index)
    {
        if (notDebugging() && cpc_model_at(index) != _f->m->model) {
            remake(cpc_model_at(index));
        }
    }

    void chooseCrtc(unsigned type)
    {
        if (notDebugging() && type != _f->crtc) {
            _f->crtc = type;
            remake(_f->m->model);
        }
    }

    void model464() { chooseModel(0); }
    void model6128() { chooseModel(1); }
    void crtc0() { chooseCrtc(0); }
    void crtc1() { chooseCrtc(1); }
    void crtc2() { chooseCrtc(2); }
    void crtc3() { chooseCrtc(3); }
    void crtc4() { chooseCrtc(4); }

    void chooseMonitor(bool green)
    {
        _f->green = green;
        _f->pictures = 0;   /* drawn again in its colors */
    }

    /* ---- Files and the tape ------------------------------------------------ */

    bool hasTape() { return tape_loaded(&_f->m->tape); }

    void open()
    {
        UIFileDialog dialog(UIFileDialog::MODE_OPEN, "Open");
        CoreError err;
        UIString entry;
        dialog.addFilter("Snapshots, tapes, disks and ZIP archives",
                         "*.sna;*.cdt;*.tzx;*.dsk;*.zip");
        dialog.addFilter("All files", "*");
        hold(true);
        if (dialog.exec(root()) == UI_COMMAND_OK) {
            const char *path = dialog.path().cStr();
            bool zip = core_path_match(CORE_STR_LIT("*.zip"), core_str_from_cstr(path), true);
            if (!zip || pickInArchive("Open", path, front_openable, &entry)) {
                bool audio = releaseAudio();
                bool ok = front_open(_f, path, zip ? entry.cStr() : NULL, false, NULL, &err);
                adoptMachine(&_f->m->sound, CPC_CPU_HZ, CPC_FRAME_TSTATES, audio);
                showTitle();
                if (!ok) {
                    showError("Open", err);
                }
            }
        }
        hold(false);
    }

    void saveSnapshot()
    {
        UIFileDialog dialog(UIFileDialog::MODE_SAVE, "Save snapshot");
        CoreError err;
        dialog.addFilter("Snapshots", "*.sna");
        dialog.setFileName("snapshot.sna");
        hold(true);
        if (dialog.exec(root()) == UI_COMMAND_OK && !front_save(_f, dialog.path().cStr(), &err)) {
            showError("Save snapshot", err);
        }
        hold(false);
    }

    void play() { cpc_machine_press_play(_f->m, !_f->m->tape_pressed); }

    void rewind()
    {
        cpc_machine_press_play(_f->m, false);
        tape_rewind(&_f->m->tape);
    }

    void eject() { cpc_machine_eject_tape(_f->m); }

    void fastLoad() { front_set_tape_traps(_f, !_f->tape_traps); }

    /* The tape's blocks (the current one marked): the one picked is where
     * it goes on from, PLAY up. */
    void browse()
    {
        Tape *tape = &_f->m->tape;
        UICompletions blocks;
        CoreStrBuf label;
        char text[TAPE_DESCRIPTION_SIZE];
        size_t i;
        core_strbuf_init(&label);
        for (i = 0; i < tape->block_count; i++) {
            tape_describe(tape, i, text, sizeof text);
            core_strbuf_clear(&label);
            core_strbuf_append_fmt(&label, "%3u  %s", (unsigned)(i + 1), text);
            blocks.add(core_strbuf_view(&label), CORE_STR_LIT(""),
                       i == tape->cursor.block ? CORE_STR_LIT("current") : CORE_STR_LIT(""),
                       CORE_STR_LIT(""), -1, UI_TOKEN_TEXT, 0);
        }
        core_strbuf_fini(&label);
        UIPickDialog pick("Browse tape", blocks);
        hold(true);
        if (pick.exec(root()) == UI_COMMAND_OK) {
            cpc_machine_press_play(_f->m, false);
            tape_seek(tape, (size_t)pick.picked());
        }
        hold(false);
    }

    /* ---- Disks ------------------------------------------------------------- */

    void driveA() { _drive = 0; }
    void driveB() { _drive = 1; }

    bool hasDisk()
    {
        return cpc_machine_has_disks(_f->m) && disk_present(cpc_machine_disk(_f->m, _drive));
    }

    void insertDisk()
    {
        UIFileDialog dialog(UIFileDialog::MODE_OPEN, "Insert disk");
        CoreError err;
        UIString entry;
        dialog.addFilter("Disks and ZIP archives", "*.dsk;*.zip");
        dialog.addFilter("All files", "*");
        hold(true);
        if (dialog.exec(root()) == UI_COMMAND_OK) {
            const char *path = dialog.path().cStr();
            bool zip = core_path_match(CORE_STR_LIT("*.zip"), core_str_from_cstr(path), true);
            if (!zip || pickInArchive("Insert disk", path, front_openable, &entry)) {
                bool audio = releaseAudio();
                bool ok = front_insert_disk(_f, _drive, path, zip ? entry.cStr() : NULL, &err);
                adoptMachine(&_f->m->sound, CPC_CPU_HZ, CPC_FRAME_TSTATES, audio);
                showTitle();
                if (!ok) {
                    showError("Insert disk", err);
                }
            }
        }
        hold(false);
    }

    void ejectDisk()
    {
        CoreError err;
        if (!front_eject_disk(_f, _drive, &err)) {
            showError("Eject disk", err);
        }
    }

    void saveDisk()
    {
        UIFileDialog dialog(UIFileDialog::MODE_SAVE, "Save disk as");
        CoreError err;
        dialog.addFilter("Disks", "*.dsk");
        dialog.setFileName("disk.dsk");
        hold(true);
        if (dialog.exec(root()) == UI_COMMAND_OK &&
            !front_save_disk(_f, _drive, dialog.path().cStr(), &err)) {
            showError("Save disk as", err);
        }
        hold(false);
    }

    void writeProtect()
    {
        Disk *disk = cpc_machine_disk(_f->m, _drive);
        disk->write_protected = !disk->write_protected;
    }

    void color() { chooseMonitor(false); }

    void green() { chooseMonitor(true); }
};

const EmuWindow::Choice Cpc51Window::MODELS[2] = {
    { "machine.model464", "Amstrad CPC &464", 0, UI_ACTION(Cpc51Window, model464) },
    { "machine.model6128", "Amstrad CPC &6128", 1, UI_ACTION(Cpc51Window, model6128) },
};

const EmuWindow::Choice Cpc51Window::CRTCS[CPC_CRTC_TYPES] = {
    { "machine.crtc0", "Type &0 (HD6845S / UM6845)", 0, UI_ACTION(Cpc51Window, crtc0) },
    { "machine.crtc1", "Type &1 (UM6845R)", 1, UI_ACTION(Cpc51Window, crtc1) },
    { "machine.crtc2", "Type &2 (MC6845)", 2, UI_ACTION(Cpc51Window, crtc2) },
    { "machine.crtc3", "Type &3 (AMS40489)", 3, UI_ACTION(Cpc51Window, crtc3) },
    { "machine.crtc4", "Type &4 (AMS40226)", 4, UI_ACTION(Cpc51Window, crtc4) },
};

const EmuWindow::Choice Cpc51Window::MONITORS[2] = {
    { "options.monitorColor", "&Color (CTM644)", 0, UI_ACTION(Cpc51Window, color) },
    { "options.monitorGreen", "&Green (GT65)", 1, UI_ACTION(Cpc51Window, green) },
};

const EmuWindow::Choice Cpc51Window::DRIVES[CPC_DRIVES] = {
    { "disk.driveA", "Drive &A", 0, UI_ACTION(Cpc51Window, driveA) },
    { "disk.driveB", "Drive &B", 1, UI_ACTION(Cpc51Window, driveB) },
};

int window_run(Front *front)
{
    EmuWindow *app = new Cpc51Window(front);   /* its picture is too big for the stack */
    int result = app->run(0, NULL);
    delete app;
    return result;
}
