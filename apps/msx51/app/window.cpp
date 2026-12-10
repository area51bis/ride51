/*
 * apps/msx51/app/window.cpp - The MSX emulator standalone (D-051): an
 * EmuWindow (the screen, the common commands and the running) with the
 * MSX's picture and keyboard.
 *
 *   File       Open... (a cartridge into slot 1, the machine switched on
 *              again; a tape into the deck; a disk into drive A; or a ZIP
 *              archive of one), Exit
 *   Machine    Capture keyboard (Ctrl+Alt+G), Pause, Reset; Model (C-BIOS
 *              MSX1 and MSX2, at 50 Hz, Brazilian, Japanese; Philips VG 8020,
 *              NMS 8245, the other layouts' machines: switched on at once);
 *              Joystick (the arrows and the Alt keys as joystick 1)
 *   Cartridge  Slot 1, Slot 2 (Insert..., Eject; slot 2: MSX-MUSIC, C-BIOS's
 *              ROM and the YM2413); Mapper (Automatic, the
 *              mapper guessed; Plain, ASCII8, ASCII16, Konami, ASCII16-X,
 *              Konami SCC: slot 1's cartridge reopened with it). Each change switches the
 *              machine on again, as one must.
 *   Tape       New... (a blank tape), Insert..., Rewind, Browse... (where it
 *              goes on from), Save as..., Eject; Fast load (TAPION and
 *              TAPIN, TAPOON and TAPOUT at once, full speed while the tape
 *              turns). What the MSX saves on a CAS tape is written back to
 *              its file when it is ejected or msx51 ends.
 *   Disk       Disk interface (the Philips one in slot 2: the machine
 *              switched on again; MSX-BASIC's models without a drive of
 *              their own only); Drive (A, B),
 *              Insert..., Eject, Save as..., Write protect. A disk's
 *              changes are written back to its file when it is ejected or
 *              msx51 ends.
 *   Options    Sound, Full speed
 *   View       Style, Theme
 *   Status     Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * While a debugger drives the machine, what switches it on again or makes
 * it anew (Open, the cartridges, Model, Mapper, Disk interface, a disk
 * without the interface) and Reset and Pause are its.
 * The title says slot 1's cartridge and its mapper, and whether it was
 * guessed, the tape and drive A's disk.
 *
 * Keys by position (front_key); Right Ctrl is never the MSX's.
 */
#include "msx51.h"

#include "core/path.h"
#include "emu/window/EmuWindow.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIMenuBar.h"

#include <string.h>

class Msx51Window : public EmuWindow {
public:
    explicit Msx51Window(Front *front)
        : EmuWindow("msx51", &front->o->common, &front->m->sound, &front->audio, MSX_CPU_HZ,
                    msx_machine_frame_tstates(front->m), false),
          _f(front), _mapper(front->o->mapper), _drive(0)
    {
        memset(_picture, 0, sizeof _picture);
        setInitialSize(100, 44);
        setDebugServer(front->server);
        setInput(front->controllers);
    }

    virtual bool commandChecked(UICommandId id)
    {
        const Choice *c;
        if ((c = findChoice(id, MODELS, CORE_ARRAY_COUNT(MODELS))) != NULL) {
            return _f->m->model == msx_model_at((unsigned)c->value);
        }
        if ((c = findChoice(id, MAPPERS, CORE_ARRAY_COUNT(MAPPERS))) != NULL) {
            return _mapper == (MsxMapper)c->value;
        }
        if (id == UICommandId("tape.fastLoad")) {
            return _f->tape_traps;
        }
        if (id == UICommandId("machine.joystick")) {
            return _f->joystick;
        }
        if (id == UICommandId("cartridge.msxMusic")) {
            return front_has_msx_music(_f);
        }
        if (id == UICommandId("disk.interface")) {
            return msx_machine_disk_in_slot(_f->m);
        }
        if (id == UICommandId("disk.writeProtect")) {
            return hasDisk() && msx_machine_disk(_f->m, _drive)->write_protected;
        }
        if ((c = findChoice(id, DRIVES, CORE_ARRAY_COUNT(DRIVES))) != NULL) {
            return _drive == (unsigned)c->value;
        }
        return EmuWindow::commandChecked(id);
    }

    /* The model and the mapper, while not debugging (they switch the machine on again). */
    virtual bool commandEnabled(UICommandId id)
    {
        if (findChoice(id, MODELS, CORE_ARRAY_COUNT(MODELS)) != NULL ||
            findChoice(id, MAPPERS, CORE_ARRAY_COUNT(MAPPERS)) != NULL) {
            return notDebugging();
        }
        return EmuWindow::commandEnabled(id);
    }

protected:
    virtual EmuTime machineNow() { return msx_machine_now(_f->m); }

    virtual void machineReset() { msx_machine_reset(_f->m); }

    virtual bool machineRun(EmuTime target, int *result)
    {
        CORE_UNUSED(result);
        msx_machine_run(_f->m, target);
        front_poll(_f);
        return true;   /* an MSX runs until it is switched off */
    }

    /* Fast load: the tape turning at full speed. */
    virtual bool machineWantsFullSpeed() { return front_loading(_f); }

    virtual void buildInterface()
    {
        UIMenuBar *bar = new UIMenuBar(&commands());
        UIMenu *file = new UIMenu("&File");
        UIMenu *machine = new UIMenu("&Machine");
        UIMenu *cartridge = new UIMenu("&Cartridge");
        UIMenu *slot1 = new UIMenu("Slot &1");
        UIMenu *slot2 = new UIMenu("Slot &2");
        UIMenu *tape = new UIMenu("&Tape");
        UIMenu *disk = new UIMenu("&Disk");
        addCommand("file.open", "&Open...", UIShortcut(), UI_ACTION(Msx51Window, open),
                   UI_CONDITION(Msx51Window, notDebugging));
        addCommand("cartridge.insert1", "&Insert...", UIShortcut(),
                   UI_ACTION(Msx51Window, insert1), UI_CONDITION(Msx51Window, notDebugging));
        addCommand("cartridge.eject1", "&Eject", UIShortcut(), UI_ACTION(Msx51Window, eject1),
                   UI_CONDITION(Msx51Window, canEject1));
        addCommand("cartridge.insert2", "&Insert...", UIShortcut(),
                   UI_ACTION(Msx51Window, insert2), UI_CONDITION(Msx51Window, notDebugging));
        addCommand("cartridge.eject2", "&Eject", UIShortcut(), UI_ACTION(Msx51Window, eject2),
                   UI_CONDITION(Msx51Window, canEject2));
        addCommand("cartridge.msxMusic", "&MSX-MUSIC", UIShortcut(),
                   UI_ACTION(Msx51Window, msxMusic), UI_CONDITION(Msx51Window, notDebugging));
        addCommand("tape.new", "&New...", UIShortcut(), UI_ACTION(Msx51Window, newTape));
        addCommand("tape.insert", "&Insert...", UIShortcut(), UI_ACTION(Msx51Window, insertTape));
        addCommand("tape.saveAs", "&Save as...", UIShortcut(), UI_ACTION(Msx51Window, saveTape),
                   UI_CONDITION(Msx51Window, tapeTakesSaves));
        addCommand("tape.rewind", "&Rewind", UIShortcut(), UI_ACTION(Msx51Window, rewind),
                   UI_CONDITION(Msx51Window, hasTape));
        addCommand("tape.browse", "&Browse...", UIShortcut(), UI_ACTION(Msx51Window, browse),
                   UI_CONDITION(Msx51Window, hasTape));
        addCommand("tape.eject", "&Eject", UIShortcut(), UI_ACTION(Msx51Window, ejectTape),
                   UI_CONDITION(Msx51Window, tapeIn));
        addCommand("tape.fastLoad", "&Fast load", UIShortcut(),
                   UI_ACTION(Msx51Window, fastLoad));
        addCommand("machine.joystick", "&Joystick", UIShortcut(),
                   UI_ACTION(Msx51Window, joystick));
        addCommand("disk.interface", "Disk &interface", UIShortcut(),
                   UI_ACTION(Msx51Window, diskInterface), UI_CONDITION(Msx51Window, canPlugDisk));
        addCommand("disk.insert", "&Insert...", UIShortcut(), UI_ACTION(Msx51Window, insertDisk),
                   UI_CONDITION(Msx51Window, canInsertDisk));
        addCommand("disk.eject", "&Eject", UIShortcut(), UI_ACTION(Msx51Window, ejectDisk),
                   UI_CONDITION(Msx51Window, hasDisk));
        addCommand("disk.saveAs", "&Save as...", UIShortcut(), UI_ACTION(Msx51Window, saveDisk),
                   UI_CONDITION(Msx51Window, hasDisk));
        addCommand("disk.writeProtect", "&Write protect", UIShortcut(),
                   UI_ACTION(Msx51Window, writeProtect), UI_CONDITION(Msx51Window, hasDisk));
        file->addCommand("file.open");
        file->addSeparator();
        file->addCommand("app.exit");
        addMachineItems(machine);
        machine->addSeparator();
        machine->addSubmenu(choiceMenu("M&odel", MODELS, CORE_ARRAY_COUNT(MODELS)));
        machine->addCommand("machine.joystick");
        slot1->addCommand("cartridge.insert1");
        slot1->addCommand("cartridge.eject1");
        slot2->addCommand("cartridge.insert2");
        slot2->addCommand("cartridge.eject2");
        slot2->addSeparator();
        slot2->addCommand("cartridge.msxMusic");
        cartridge->addSubmenu(slot1);
        cartridge->addSubmenu(slot2);
        cartridge->addSeparator();
        cartridge->addSubmenu(choiceMenu("&Mapper", MAPPERS, CORE_ARRAY_COUNT(MAPPERS)));
        bar->addMenu(file);
        bar->addMenu(machine);
        tape->addCommand("tape.new");
        tape->addCommand("tape.insert");
        tape->addCommand("tape.rewind");
        tape->addCommand("tape.browse");
        tape->addCommand("tape.saveAs");
        tape->addCommand("tape.eject");
        tape->addSeparator();
        tape->addCommand("tape.fastLoad");
        disk->addCommand("disk.interface");
        disk->addSeparator();
        disk->addSubmenu(choiceMenu("&Drive", DRIVES, CORE_ARRAY_COUNT(DRIVES)));
        disk->addSeparator();
        disk->addCommand("disk.insert");
        disk->addCommand("disk.eject");
        disk->addCommand("disk.saveAs");
        disk->addSeparator();
        disk->addCommand("disk.writeProtect");
        bar->addMenu(cartridge);
        bar->addMenu(tape);
        bar->addMenu(disk);
        bar->addMenu(createOptionsMenu());
        bar->addMenu(createViewMenu());
        setBars(bar, createStatusBar());
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_cstr(out, "msx51 - ");
        front_describe(_f, out);
    }

    virtual void machineDraw()
    {
        if (front_picture_due(_f)) {
            UIImage image;
            front_render(_f, _picture, TMS_PICTURE_MAX_WIDTH);
            image.pixels = _picture;
            image.width = (int)tms_picture_width(&_f->m->vdp);
            image.height = (int)tms_picture_rows(&_f->m->vdp);   /* interlaced: twice */
            image.stride = TMS_PICTURE_MAX_WIDTH;
            image.aspectW = TMS_PICTURE_WIDTH;     /* the V9938's half pixels as wide */
            image.aspectH = (int)msx_machine_picture_height(_f->m);
            view()->setImage(image);
        }
    }

    virtual EmuTime machinePictureAt() { return msx_machine_picture_at(_f->m); }

    virtual void pictureKey(PlatScancode scancode, bool down)
    {
        front_key(_f, (unsigned)scancode, down);
    }

private:
    static const Choice MODELS[14];
    static const Choice MAPPERS[MSX_MAPPER_COUNT + 1];
    static const Choice DRIVES[MSX_DISK_DRIVES];

    Front    *_f;
    MsxMapper _mapper;     /* what slot 1's cartridge is opened with */
    unsigned  _drive;      /* the drive Disk's commands act on */
    uint32_t  _picture[TMS_PICTURE_MAX_WIDTH * TMS_PICTURE_MAX_HEIGHT * 2];   /* interlaced */

    /* A cartridge changed switches the machine on again: not while debugging. */
    bool canEject1() { return notDebugging() && msx_machine_cartridge(_f->m, 0) != NULL; }
    bool canEject2() { return notDebugging() && msx_machine_cartridge(_f->m, 1) != NULL; }
    /* a disk without the interface plugs it in: not while debugging */
    bool canInsertDisk() { return notDebugging() || _f->m->disk != NULL; }
    /* the NMS 1200, on a model without a drive of its own */
    bool canPlugDisk() { return notDebugging() && _f->m->model->disk == NULL; }
    bool hasTape() { return tape_loaded(&_f->m->tape); }

    /* A tape in the deck: one that plays, or a blank one. */
    bool tapeIn() { return hasTape() || _f->m->tape_recording; }

    bool tapeTakesSaves()
    {
        size_t size;
        return msx_machine_tape_cas(_f->m, &size) != NULL;
    }

    bool hasDisk()
    {
        const Disk *disk = msx_machine_disk(_f->m, _drive);
        return disk != NULL && disk_present(disk);
    }

    /* The machine made again (another model): switched on. */
    void chooseModel(unsigned index)
    {
        CoreError err;
        bool audio;
        if (msx_model_at(index) == _f->m->model) {
            return;
        }
        audio = releaseAudio();
        if (!front_make_machine(_f, msx_model_at(index), &err)) {
            showError("Model", err);
        }
        adoptMachine(&_f->m->sound, MSX_CPU_HZ, msx_machine_frame_tstates(_f->m), audio);
        showTitle();
    }

    void cbios() { chooseModel(0); }
    void cbiosEu() { chooseModel(1); }
    void cbiosBr() { chooseModel(2); }
    void cbiosJp() { chooseModel(3); }
    void vg8020() { chooseModel(4); }
    void nms8245() { chooseModel(13); }
    void svi728Es() { chooseModel(5); }
    void v20Fr() { chooseModel(6); }
    void cf2700De() { chooseModel(7); }
    void cf2700Gb() { chooseModel(8); }
    void cbios2() { chooseModel(9); }
    void cbios2Eu() { chooseModel(10); }
    void cbios2Br() { chooseModel(11); }
    void cbios2Jp() { chooseModel(12); }

    void chooseMapper(MsxMapper mapper)
    {
        CoreError err;
        _mapper = mapper;
        if (!front_set_mapper(_f, 0, mapper, &err)) {
            showError("Mapper", err);
        }
        showTitle();
    }

    void mapperGuess() { chooseMapper(MSX_MAPPER_GUESS); }
    void mapperPlain() { chooseMapper(MSX_MAPPER_PLAIN); }
    void mapperAscii8() { chooseMapper(MSX_MAPPER_ASCII8); }
    void mapperAscii16() { chooseMapper(MSX_MAPPER_ASCII16); }
    void mapperKonami() { chooseMapper(MSX_MAPPER_KONAMI); }
    void mapperAscii16x() { chooseMapper(MSX_MAPPER_ASCII16X); }
    void mapperKonamiScc() { chooseMapper(MSX_MAPPER_KONAMI_SCC); }

    /* ---- Files ------------------------------------------------------------ */

    /* A file chosen (`filters`: its name and patterns, then "All files"), a ZIP archive's
     * entry picked; false: none. */
    bool choose(const char *title, const char *filter, const char *patterns,
                EmuOpenableFn openable, UIString *path, UIString *entry, bool *zip)
    {
        UIFileDialog dialog(UIFileDialog::MODE_OPEN, title);
        bool ok;
        dialog.addFilter(filter, patterns);
        dialog.addFilter("All files", "*");
        hold(true);
        ok = dialog.exec(root()) == UI_COMMAND_OK;
        hold(false);
        if (!ok) {
            return false;
        }
        *path = dialog.path();
        *zip = core_path_match(CORE_STR_LIT("*.zip"), core_str_from_cstr(path->cStr()), true);
        return !*zip || pickInArchive(title, path->cStr(), openable, entry);
    }

    void open()
    {
        UIString path, entry;
        CoreError err;
        bool zip;
        if (choose("Open", "Cartridges, tapes, disks and ZIP archives",
                   "*.rom;*.mx1;*.mx2;*.cas;*.tsx;*.tzx;*.dsk;*.zip", front_openable, &path, &entry,
                   &zip) &&
            !front_open(_f, path.cStr(), zip ? entry.cStr() : NULL, _mapper, false, &err)) {
            showError("Open", err);
        }
        showTitle();
    }

    void insert(unsigned slot)
    {
        UIString path, entry;
        CoreError err;
        bool zip;
        if (choose("Insert cartridge", "Cartridges and ZIP archives", "*.rom;*.mx1;*.mx2;*.zip",
                   front_openable, &path, &entry, &zip) &&
            !front_open_cartridge(_f, slot, path.cStr(), zip ? entry.cStr() : NULL,
                                  slot == 0 ? _mapper : MSX_MAPPER_GUESS, &err)) {
            showError("Insert cartridge", err);
        }
        showTitle();
    }

    void msxMusic()
    {
        CoreError err;
        if (!front_msx_music(_f, !front_has_msx_music(_f), &err)) {
            showError("MSX-MUSIC", err);
        }
        showTitle();
    }

    void insert1() { insert(0); }
    void insert2() { insert(1); }

    void insertTape()
    {
        UIString path, entry;
        CoreError err;
        bool zip;
        if (choose("Insert tape", "Tapes and ZIP archives", "*.cas;*.tsx;*.tzx;*.zip",
                   front_openable, &path, &entry, &zip) &&
            !front_open_tape(_f, path.cStr(), zip ? entry.cStr() : NULL, false, &err)) {
            showError("Insert tape", err);
        }
        showTitle();
    }

    void rewind() { msx_machine_rewind_tape(_f->m); }

    /* The block picked is where the tape goes on from. */
    void browse()
    {
        size_t block;
        if (pickTapeBlock(&_f->m->tape, &block)) {
            msx_machine_seek_tape(_f->m, block);
        }
    }

    void ejectTape()
    {
        CoreError err;
        if (!front_eject_tape(_f, &err)) {
            showError("Eject tape", err);
        }
        showTitle();
    }

    /* A blank tape: an empty CAS file, where what the MSX saves goes. */
    void newTape()
    {
        UIFileDialog dialog(UIFileDialog::MODE_SAVE, "New tape");
        CoreError err;
        dialog.addFilter("Tapes", "*.cas");
        dialog.setFileName("tape.cas");
        hold(true);
        if (dialog.exec(root()) == UI_COMMAND_OK &&
            !front_new_tape(_f, dialog.path().cStr(), &err)) {
            showError("New tape", err);
        }
        hold(false);
        showTitle();
    }

    void saveTape()
    {
        UIFileDialog dialog(UIFileDialog::MODE_SAVE, "Save tape as");
        CoreError err;
        dialog.addFilter("Tapes", "*.cas");
        dialog.setFileName("tape.cas");
        hold(true);
        if (dialog.exec(root()) == UI_COMMAND_OK &&
            !front_save_tape(_f, dialog.path().cStr(), &err)) {
            showError("Save tape as", err);
        }
        hold(false);
        showTitle();
    }

    /* ---- Disks ------------------------------------------------------------ */

    void diskInterface()
    {
        CoreError err;
        if (!front_plug_disk(_f, !msx_machine_disk_in_slot(_f->m), &err)) {
            showError("Disk interface", err);
        }
        showTitle();
    }

    void driveA() { _drive = 0; }
    void driveB() { _drive = 1; }

    void insertDisk()
    {
        UIString path, entry;
        CoreError err;
        bool zip;
        if (choose("Insert disk", "Disks and ZIP archives", "*.dsk;*.zip", front_openable, &path,
                   &entry, &zip) &&
            !front_insert_disk(_f, _drive, path.cStr(), zip ? entry.cStr() : NULL, &err)) {
            showError("Insert disk", err);
        }
        showTitle();
    }

    void ejectDisk()
    {
        CoreError err;
        if (!front_eject_disk(_f, _drive, &err)) {
            showError("Eject disk", err);
        }
        showTitle();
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
        Disk *disk = msx_machine_disk(_f->m, _drive);
        disk->write_protected = !disk->write_protected;
    }

    void joystick()
    {
        front_set_joystick(_f, !_f->joystick);
    }

    void fastLoad()
    {
        _f->tape_traps = !_f->tape_traps;
        msx_machine_set_tape_traps(_f->m, _f->tape_traps);
    }

    void eject(unsigned slot)
    {
        front_eject(_f, slot);
        showTitle();
    }

    void eject1() { eject(0); }
    void eject2() { eject(1); }
};

const EmuWindow::Choice Msx51Window::MODELS[14] = {
    { "machine.modelCbios", "C-BIOS &MSX1", 0, UI_ACTION(Msx51Window, cbios) },
    { "machine.modelCbiosEu", "C-BIOS MSX1 (&50 Hz)", 1, UI_ACTION(Msx51Window, cbiosEu) },
    { "machine.modelCbiosBr", "C-BIOS MSX1 (&Brazil)", 2, UI_ACTION(Msx51Window, cbiosBr) },
    { "machine.modelCbiosJp", "C-BIOS MSX1 (&Japan)", 3, UI_ACTION(Msx51Window, cbiosJp) },
    { "machine.modelCbiosMsx2", "C-BIOS MS&X2", 9, UI_ACTION(Msx51Window, cbios2) },
    { "machine.modelCbiosMsx2Eu", "C-BIOS MSX2 (5&0 Hz)", 10, UI_ACTION(Msx51Window, cbios2Eu) },
    { "machine.modelCbiosMsx2Br", "C-BIOS MSX2 (B&razil)", 11,
      UI_ACTION(Msx51Window, cbios2Br) },
    { "machine.modelCbiosMsx2Jp", "C-BIOS MSX2 (Ja&pan)", 12, UI_ACTION(Msx51Window, cbios2Jp) },
    { "machine.modelVg8020", "Philips &VG 8020", 4, UI_ACTION(Msx51Window, vg8020) },
    { "machine.modelNms8245", "Philips &NMS 8245", 13, UI_ACTION(Msx51Window, nms8245) },
    { "machine.modelSvi728Es", "&Spectravideo SVI-728 (Spain)", 5,
      UI_ACTION(Msx51Window, svi728Es) },
    { "machine.modelV20Fr", "&Canon V-20 (France)", 6, UI_ACTION(Msx51Window, v20Fr) },
    { "machine.modelCf2700De", "Panasonic CF-2700 (&Germany)", 7,
      UI_ACTION(Msx51Window, cf2700De) },
    { "machine.modelCf2700Gb", "Panasonic CF-2700 (&UK)", 8, UI_ACTION(Msx51Window, cf2700Gb) },
};

const EmuWindow::Choice Msx51Window::MAPPERS[MSX_MAPPER_COUNT + 1] = {
    { "cartridge.mapperAuto", "&Automatic", MSX_MAPPER_GUESS, UI_ACTION(Msx51Window, mapperGuess) },
    { "cartridge.mapperPlain", "&Plain", MSX_MAPPER_PLAIN, UI_ACTION(Msx51Window, mapperPlain) },
    { "cartridge.mapperAscii8", "ASCII&8", MSX_MAPPER_ASCII8,
      UI_ACTION(Msx51Window, mapperAscii8) },
    { "cartridge.mapperAscii16", "ASCII&16", MSX_MAPPER_ASCII16,
      UI_ACTION(Msx51Window, mapperAscii16) },
    { "cartridge.mapperKonami", "&Konami", MSX_MAPPER_KONAMI,
      UI_ACTION(Msx51Window, mapperKonami) },
    { "cartridge.mapperAscii16x", "ASCII16-&X", MSX_MAPPER_ASCII16X,
      UI_ACTION(Msx51Window, mapperAscii16x) },
    { "cartridge.mapperKonamiScc", "Konami &SCC", MSX_MAPPER_KONAMI_SCC,
      UI_ACTION(Msx51Window, mapperKonamiScc) },
};

const EmuWindow::Choice Msx51Window::DRIVES[MSX_DISK_DRIVES] = {
    { "disk.driveA", "Drive &A", 0, UI_ACTION(Msx51Window, driveA) },
    { "disk.driveB", "Drive &B", 1, UI_ACTION(Msx51Window, driveB) },
};

int window_run(Front *front)
{
    EmuWindow *app = new Msx51Window(front);   /* its picture is too big for the stack */
    int result = app->run(0, NULL);
    delete app;
    return result;
}
