/*
 * apps/zx51/app/window.cpp - The Spectrum emulator standalone (D-051): an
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
 * While a debugger drives the machine, Open, Model, Reset and Pause are
 * its. A snapshot of another model switches the model.
 *
 * The picture is the whole visible frame (352x296, border included) with
 * square pixels; it is drawn again after a frame in which the screen or
 * the border changed, or FLASH swapped.
 *
 * Keys by position (front_key); Right Ctrl is never the Spectrum's.
 */
#include "zx51.h"

#include "core/alloc.h"
#include "core/path.h"
#include "emu/window/EmuWindow.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIMenuBar.h"
#include "ui/widgets/UIMessageBox.h"
#include "ui/widgets/UIPickDialog.h"

#include <string.h>

/* The disk images zx51 opens and saves (zx_disk_image). */
#define DISK_PATTERNS "*.trd;*.scl;*.fdi;*.udi;*.td0;*.dsk"

class Zx51Window : public EmuWindow {
public:
    explicit Zx51Window(Front *front)
        : EmuWindow("zx51", &front->o->common, &front->m->sound, &front->audio,
                    front->m->model->cpu_hz, front->m->model->frame_tstates, false),
          _f(front), _drive(0)
    {
        memset(_picture, 0, sizeof _picture);
        setInitialSize(132, 58);   /* the picture three times, and the bars */
        setDebugServer(front->server);
    }

    virtual bool commandChecked(UICommandId id)
    {
        if (id == UICommandId("tape.play")) {
            return _f->m->tape.playing;
        }
        if (id == UICommandId("tape.fastLoad")) {
            return _f->m->tape_traps;
        }
        if (id == UICommandId("machine.issue2")) {
            return _f->issue2;
        }
        if (id == UICommandId("machine.lateTimings")) {
            return _f->late;
        }
        if (id == UICommandId("machine.kempston")) {
            return _f->m->kempston;
        }
        if (id == UICommandId("disk.writeProtect")) {
            return hasDisk() && zx_machine_disk(_f->m, drive())->write_protected;
        }
        if (id == UICommandId("tape.detectLoaders")) {
            return _f->m->loader.on;
        }
        const Choice *c;
        if ((c = findChoice(id, MODELS, CORE_ARRAY_COUNT(MODELS))) != NULL) {
            return _f->m->model == zx_model_at((unsigned)c->value);
        }
        if ((c = findChoice(id, ROMS, CORE_ARRAY_COUNT(ROMS))) != NULL) {
            return front_rom_set(_f, _f->m->model)->roms == (ZxRoms)c->value;
        }
        if ((c = findChoice(id, DRIVES, CORE_ARRAY_COUNT(DRIVES))) != NULL) {
            return drive() == (unsigned)c->value;
        }
        if ((c = findChoice(id, STEREO, CORE_ARRAY_COUNT(STEREO))) != NULL) {
            return _f->stereo == (ZxAyStereo)c->value;
        }
        return EmuWindow::commandChecked(id);
    }

    /* The ROMs the model runs, while not debugging (they make the machine again). */
    virtual bool commandEnabled(UICommandId id)
    {
        const Choice *c = findChoice(id, ROMS, CORE_ARRAY_COUNT(ROMS));
        if (c != NULL) {
            return notDebugging() && zx_model_rom_set(_f->m->model, (ZxRoms)c->value) != NULL;
        }
        if ((c = findChoice(id, DRIVES, CORE_ARRAY_COUNT(DRIVES))) != NULL) {
            return (unsigned)c->value < zx_machine_drive_count(_f->m);   /* the model's */
        }
        return EmuWindow::commandEnabled(id);
    }

protected:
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

    virtual void buildInterface()
    {
        UIMenuBar *bar = new UIMenuBar(&commands());
        UIMenu *file = new UIMenu("&File");
        UIMenu *machine = new UIMenu("&Machine");
        UIMenu *tape = new UIMenu("&Tape");
        UIMenu *disk = new UIMenu("&Disk");
        addCommand("file.open", "&Open...", UIShortcut(), UI_ACTION(Zx51Window, open),
                   UI_CONDITION(Zx51Window, notDebugging));
        addCommand("file.saveSnapshot", "&Save snapshot...", UIShortcut(),
                   UI_ACTION(Zx51Window, saveSnapshot));
        addCommand("machine.issue2", "&Issue 2 board", UIShortcut(),
                   UI_ACTION(Zx51Window, issue2), UI_CONDITION(Zx51Window, hasIssue2));
        addCommand("machine.lateTimings", "&Late timings", UIShortcut(),
                   UI_ACTION(Zx51Window, lateTimings), UI_CONDITION(Zx51Window, hasLateTimings));
        addCommand("tape.play", "&Play", UIShortcut(), UI_ACTION(Zx51Window, play),
                   UI_CONDITION(Zx51Window, hasTape));
        addCommand("tape.rewind", "&Rewind", UIShortcut(), UI_ACTION(Zx51Window, rewind),
                   UI_CONDITION(Zx51Window, hasTape));
        addCommand("tape.browse", "&Browse...", UIShortcut(), UI_ACTION(Zx51Window, browse),
                   UI_CONDITION(Zx51Window, hasTape));
        addCommand("tape.eject", "&Eject", UIShortcut(), UI_ACTION(Zx51Window, eject),
                   UI_CONDITION(Zx51Window, hasTape));
        addCommand("tape.fastLoad", "&Fast load", UIShortcut(),
                   UI_ACTION(Zx51Window, fastLoad));
        addCommand("tape.detectLoaders", "&Detect loaders", UIShortcut(),
                   UI_ACTION(Zx51Window, detectLoaders));
        addCommand("machine.kempston", "&Kempston joystick", UIShortcut(),
                   UI_ACTION(Zx51Window, kempston));
        addCommand("machine.resetDos", "Reset to &TR-DOS", UIShortcut(),
                   UI_ACTION(Zx51Window, resetDos), UI_CONDITION(Zx51Window, hasBeta));
        addCommand("disk.insert", "&Insert...", UIShortcut(), UI_ACTION(Zx51Window, insertDisk),
                   UI_CONDITION(Zx51Window, canInsert));
        addCommand("disk.eject", "&Eject", UIShortcut(), UI_ACTION(Zx51Window, ejectDisk),
                   UI_CONDITION(Zx51Window, hasDisk));
        addCommand("disk.saveAs", "&Save as...", UIShortcut(), UI_ACTION(Zx51Window, saveDisk),
                   UI_CONDITION(Zx51Window, hasDisk));
        addCommand("disk.writeProtect", "&Write protect", UIShortcut(),
                   UI_ACTION(Zx51Window, writeProtect), UI_CONDITION(Zx51Window, hasDisk));
        file->addCommand("file.open");
        file->addCommand("file.saveSnapshot");
        file->addSeparator();
        file->addCommand("app.exit");
        addMachineItems(machine);
        machine->addSeparator();
        machine->addSubmenu(choiceMenu("M&odel", MODELS, CORE_ARRAY_COUNT(MODELS)));
        machine->addSubmenu(choiceMenu("&ROMs", ROMS, CORE_ARRAY_COUNT(ROMS)));
        machine->addCommand("machine.lateTimings");
        machine->addCommand("machine.issue2");
        machine->addSeparator();
        machine->addCommand("machine.kempston");
        machine->addSeparator();
        machine->addCommand("machine.resetDos");
        tape->addCommand("tape.play");
        tape->addCommand("tape.rewind");
        tape->addCommand("tape.browse");
        tape->addCommand("tape.eject");
        tape->addSeparator();
        tape->addCommand("tape.fastLoad");
        tape->addCommand("tape.detectLoaders");
        bar->addMenu(file);
        bar->addMenu(machine);
        bar->addMenu(tape);
        disk->addSubmenu(choiceMenu("&Drive", DRIVES, CORE_ARRAY_COUNT(DRIVES)));
        disk->addSeparator();
        disk->addCommand("disk.insert");
        disk->addCommand("disk.eject");
        disk->addCommand("disk.saveAs");
        disk->addSeparator();
        disk->addCommand("disk.writeProtect");
        bar->addMenu(disk);
        UIMenu *options = createOptionsMenu();
        options->addSeparator();
        options->addSubmenu(choiceMenu("&AY stereo", STEREO, CORE_ARRAY_COUNT(STEREO)));
        bar->addMenu(options);
        bar->addMenu(createViewMenu());
        setBars(bar, createStatusBar());
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_fmt(out, "zx51 - %s",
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
    static const Choice MODELS[6];
    static const Choice ROMS[ZX_ROMS_COUNT];
    static const Choice STEREO[ZX_AY_STEREO_COUNT];
    static const Choice DRIVES[ZX_MAX_DRIVES];

    Front   *_f;
    unsigned _drive;      /* the drive Disk's commands act on */
    uint32_t _picture[ZX_PICTURE_WIDTH * ZX_PICTURE_HEIGHT];
    bool notDebugging() { return _f->server == NULL; }
    bool hasTape() { return zx_tape_loaded(&_f->m->tape); }
    /* the Beta 128's drives (the Pentagon) or the +3's; a disk inserted on another model
     * makes the model of its format */
    bool hasDisks() { return zx_machine_drive_count(_f->m) > 0; }
    bool hasBeta() { return (_f->m->model->devices & ZX_DEVICE_BETA) != 0; }
    /* the drive chosen, the first if the model has not that one */
    unsigned drive() { return _drive < zx_machine_drive_count(_f->m) ? _drive : 0u; }
    bool hasDisk() { return hasDisks() && zx_disk_present(zx_machine_disk(_f->m, drive())); }
    bool canInsert() { return notDebugging(); }
    /* the Pentagon's timings do not drift */
    bool hasLateTimings() { return _f->m->model->late != ZX_LATE_NONE; }
    bool hasIssue2() { return !(_f->m->model->devices & ZX_DEVICE_ISSUE3); }

    void showError(const char *title, const CoreError &err)
    {
        messageBox(title, err.message, UI_MESSAGE_OK);
    }

    static void addFile(void *user, const char *name)
    {
        CoreStr none = CORE_STR_LIT("");
        ((UICompletions *)user)->add(core_str_from_cstr(name), none, none, none, -1,
                                     UI_TOKEN_TEXT, 0);
    }

    /* A ZIP archive with several files to open: which one (false: none). */
    bool pickInZip(const char *path, UIString *entry)
    {
        UICompletions files;
        CoreError err;
        if (!front_zip_files(path, addFile, &files, &err)) {
            showError("Open", err);
            return false;
        }
        if (files.count() == 1) {
            entry->set(files.at(0).label, files.at(0).labelLength);
            return true;
        }
        UIPickDialog pick("Open from the archive", files);
        if (pick.exec(root()) != UI_COMMAND_OK) {
            return false;
        }
        entry->set(files.at(pick.picked()).label, files.at(pick.picked()).labelLength);
        return true;
    }

    void open()
    {
        UIFileDialog dialog(UIFileDialog::MODE_OPEN, "Open");
        CoreError err;
        UIString entry;
        bool zip, chosen;
        dialog.addFilter("Snapshots, tapes, disks and ZIP archives",
                         "*.sna;*.z80;*.szx;*.tap;*.tzx;" DISK_PATTERNS ";*.zip");
        dialog.addFilter("All files", "*");
        hold(true);
        if (dialog.exec(root()) == UI_COMMAND_OK) {
            const char *path = dialog.path().cStr();
            zip = core_path_match(CORE_STR_LIT("*.zip"), core_str_from_cstr(path), true);
            chosen = !zip || pickInZip(path, &entry);
            if (chosen) {
                bool audio = releaseAudio();
                bool ok = front_open(_f, path, zip ? entry.cStr() : NULL, NULL, false, &err);
                machineMade(audio);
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
        dialog.addFilter("Snapshots", "*.z80;*.szx;*.sna");
        dialog.setFileName("snapshot.z80");
        hold(true);
        if (dialog.exec(root()) == UI_COMMAND_OK && !front_save(_f, dialog.path().cStr(), &err)) {
            showError("Save snapshot", err);
        }
        hold(false);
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
    void chooseModel(unsigned index)
    {
        const ZxModel *model = zx_model_at(index);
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

    /* ---- Disks ------------------------------------------------------------ */

    void driveA() { _drive = 0; }
    void driveB() { _drive = 1; }
    void driveC() { _drive = 2; }
    void driveD() { _drive = 3; }

    /* Disk > Insert...: a disk (or an archive's) into the drive chosen; a
     * model without the format's drives becomes its model (TR-DOS's formats the Pentagon,
     * DSK the +3). */
    void insertDisk()
    {
        UIFileDialog dialog(UIFileDialog::MODE_OPEN, "Insert disk");
        CoreError err;
        UIString entry;
        dialog.addFilter("Disks and ZIP archives", DISK_PATTERNS ";*.zip");
        dialog.addFilter("All files", "*");
        hold(true);
        if (dialog.exec(root()) == UI_COMMAND_OK) {
            const char *path = dialog.path().cStr();
            bool zip = core_path_match(CORE_STR_LIT("*.zip"), core_str_from_cstr(path), true);
            if (!zip || pickInZip(path, &entry)) {
                bool audio = releaseAudio();
                bool ok = front_insert_disk(_f, drive(), path, zip ? entry.cStr() : NULL, &err);
                machineMade(audio);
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
        if (!front_eject_disk(_f, drive(), &err)) {
            showError("Eject disk", err);
        }
    }

    void saveDisk()
    {
        UIFileDialog dialog(UIFileDialog::MODE_SAVE, "Save disk as");
        CoreError err;
        dialog.addFilter("Disks (TRD, SCL, FDI, UDI, TD0, DSK)", DISK_PATTERNS);
        dialog.setFileName(hasBeta() ? "disk.trd" : "disk.dsk");
        hold(true);
        if (dialog.exec(root()) == UI_COMMAND_OK &&
            !front_save_disk(_f, drive(), dialog.path().cStr(), &err)) {
            showError("Save disk as", err);
        }
        hold(false);
    }

    void writeProtect()
    {
        ZxDisk *disk = zx_machine_disk(_f->m, drive());
        disk->write_protected = !disk->write_protected;
    }

    void resetDos() { zx_machine_boot_dos(_f->m); }

    void model48k() { chooseModel(0); }
    void model128k() { chooseModel(1); }
    void modelPlus2a() { chooseModel(2); }
    void modelPlus3() { chooseModel(3); }
    void modelPentagon() { chooseModel(4); }
    void modelInves() { chooseModel(5); }

    void chooseRoms(ZxRoms roms)
    {
        CoreError err;
        bool audio;
        if (!notDebugging() || front_rom_set(_f, _f->m->model)->roms == roms) {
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
    void romsSinclair() { chooseRoms(ZX_ROMS_SINCLAIR); }
    void romsSpanish() { chooseRoms(ZX_ROMS_SPANISH); }
    void romsPlus2() { chooseRoms(ZX_ROMS_PLUS2); }
    void romsPlus2Spanish() { chooseRoms(ZX_ROMS_PLUS2_SPANISH); }
    void romsPlus2French() { chooseRoms(ZX_ROMS_PLUS2_FRENCH); }
    void romsPentagon() { chooseRoms(ZX_ROMS_PENTAGON); }
    void romsInves() { chooseRoms(ZX_ROMS_INVES); }
    void romsPlus3() { chooseRoms(ZX_ROMS_PLUS3); }
    void romsPlus3v41() { chooseRoms(ZX_ROMS_PLUS3_41); }
    void romsPlus3Spanish() { chooseRoms(ZX_ROMS_PLUS3_SPANISH); }

    void stereo(ZxAyStereo stereo) { front_set_stereo(_f, stereo); }
    void mono() { stereo(ZX_AY_MONO); }
    void abc() { stereo(ZX_AY_ABC); }
    void acb() { stereo(ZX_AY_ACB); }

    /* Bit 6 of port FEh with no tape: 1 (issue 2) or the EAR output. */
    void issue2()
    {
        front_set_issue2(_f, !_f->issue2);
    }

    void lateTimings()
    {
        front_set_late(_f, !_f->late);
    }

    void play()
    {
        if (_f->m->tape.playing) {
            zx_machine_stop_tape(_f->m);
        } else {
            zx_machine_play_tape(_f->m);
        }
    }

    void rewind()
    {
        zx_tape_rewind(&_f->m->tape);
    }

    void eject()
    {
        front_eject(_f);
    }

    /* The tape's blocks (the current one marked): the one picked is where
     * it goes on from, stopped. */
    void browse()
    {
        ZxTape *tape = &_f->m->tape;
        UICompletions blocks;
        CoreStrBuf label;
        char text[ZX_TAPE_DESCRIPTION_SIZE];
        size_t i;
        core_strbuf_init(&label);
        for (i = 0; i < tape->block_count; i++) {
            zx_tape_describe(tape, i, text, sizeof text);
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
            zx_machine_stop_tape(_f->m);
            zx_tape_seek(tape, (size_t)pick.picked());
        }
        hold(false);
    }

    void fastLoad()
    {
        front_set_tape_traps(_f, !_f->tape_traps);
    }

    void detectLoaders()
    {
        front_set_detect_loaders(_f, !_f->m->loader.on);
    }

    void kempston()
    {
        front_set_kempston(_f, !_f->m->kempston);
    }
};

const EmuWindow::Choice Zx51Window::MODELS[6] = {
    { "machine.model48k", "ZX Spectrum &48K", 0, UI_ACTION(Zx51Window, model48k) },
    { "machine.model128k", "ZX Spectrum &128K", 1, UI_ACTION(Zx51Window, model128k) },
    { "machine.modelPlus2a", "ZX Spectrum +2&A", 2, UI_ACTION(Zx51Window, modelPlus2a) },
    { "machine.modelPlus3", "ZX Spectrum +&3", 3, UI_ACTION(Zx51Window, modelPlus3) },
    { "machine.modelPentagon", "&Pentagon 128", 4, UI_ACTION(Zx51Window, modelPentagon) },
    { "machine.modelInves", "&Inves Spectrum+", 5, UI_ACTION(Zx51Window, modelInves) },
};

const EmuWindow::Choice Zx51Window::ROMS[ZX_ROMS_COUNT] = {
    { "machine.romsSinclair", "&Sinclair (English)", ZX_ROMS_SINCLAIR,
      UI_ACTION(Zx51Window, romsSinclair) },
    { "machine.romsSpanish", "Sinclair (S&panish)", ZX_ROMS_SPANISH,
      UI_ACTION(Zx51Window, romsSpanish) },
    { "machine.romsPlus2", "+&2 (English)", ZX_ROMS_PLUS2, UI_ACTION(Zx51Window, romsPlus2) },
    { "machine.romsPlus2Spanish", "+2 (Spa&nish)", ZX_ROMS_PLUS2_SPANISH,
      UI_ACTION(Zx51Window, romsPlus2Spanish) },
    { "machine.romsPlus2French", "+2 (&French)", ZX_ROMS_PLUS2_FRENCH,
      UI_ACTION(Zx51Window, romsPlus2French) },
    { "machine.romsPentagon", "P&entagon's (TR-DOS in the menu)", ZX_ROMS_PENTAGON,
      UI_ACTION(Zx51Window, romsPentagon) },
    { "machine.romsInves", "In&vestronica's (the Inves)", ZX_ROMS_INVES,
      UI_ACTION(Zx51Window, romsInves) },
    { "machine.romsPlus3", "+&3 v4.0 (English)", ZX_ROMS_PLUS3, UI_ACTION(Zx51Window, romsPlus3) },
    { "machine.romsPlus3v41", "+3 v4.&1 (English)", ZX_ROMS_PLUS3_41,
      UI_ACTION(Zx51Window, romsPlus3v41) },
    { "machine.romsPlus3Spanish", "+3 (Spanis&h)", ZX_ROMS_PLUS3_SPANISH,
      UI_ACTION(Zx51Window, romsPlus3Spanish) },
};

const EmuWindow::Choice Zx51Window::DRIVES[ZX_MAX_DRIVES] = {
    { "disk.driveA", "Drive &A", 0, UI_ACTION(Zx51Window, driveA) },
    { "disk.driveB", "Drive &B", 1, UI_ACTION(Zx51Window, driveB) },
    { "disk.driveC", "Drive &C", 2, UI_ACTION(Zx51Window, driveC) },
    { "disk.driveD", "Drive &D", 3, UI_ACTION(Zx51Window, driveD) },
};

const EmuWindow::Choice Zx51Window::STEREO[ZX_AY_STEREO_COUNT] = {
    { "options.ayMono", "&Mono", ZX_AY_MONO, UI_ACTION(Zx51Window, mono) },
    { "options.ayAbc", "&ABC (A left, B centre, C right)", ZX_AY_ABC, UI_ACTION(Zx51Window, abc) },
    { "options.ayAcb", "A&CB (A left, C centre, B right)", ZX_AY_ACB, UI_ACTION(Zx51Window, acb) },
};

EmuWindow *window_create(Front *front)
{
    return new Zx51Window(front);              /* its picture is too big for the stack */
}

int window_run(Front *front)
{
    EmuWindow *app = window_create(front);
    int result = app->run(0, NULL);
    delete app;
    return result;
}
