/*
 * apps/ride-msx/app/window.cpp - The MSX emulator standalone (D-051): an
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
 *              its file when it is ejected or ride-msx ends.
 *   Disk       Disk interface (the Philips one in slot 2: the machine
 *              switched on again; MSX-BASIC's models without a drive of
 *              their own only); Drive (A, B),
 *              Insert..., Eject, Save as..., Write protect. A disk's
 *              changes are written back to its file when it is ejected or
 *              ride-msx ends.
 *   Options    Sound, Full speed
 *   View       Style, Theme
 *   Status     Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * as data/emulators/ride-msx.json describes them (D-135): here what each does.
 * While a debugger drives the machine, what switches it on again or makes
 * it anew (Open, the cartridges, Model, Mapper, Disk interface, a disk
 * without the interface) and Reset and Pause are its.
 * The title says slot 1's cartridge and its mapper, and whether it was
 * guessed, the tape and drive A's disk.
 *
 * Keys by position (front_key); Right Ctrl is never the MSX's.
 */
#include "ride_msx.h"

#include "emu/window/EmuWindow.h"

#include <string.h>

class RideMsxWindow : public EmuWindow {
public:
    explicit RideMsxWindow(Front *front)
        : EmuWindow("ride-msx", &front->o->common, &front->m->sound, &front->audio, MSX_CPU_HZ,
                    msx_machine_frame_tstates(front->m), false),
          _f(front), _mapper(front_mapper_of(front_setting_id(front->o, MSX_SET_MAPPER))),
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
        if (id == UICommandId("disk.interface")) {
            return msx_machine_disk_in_slot(_f->m);
        }
        if (id == UICommandId("disk.writeProtect")) {
            return hasDisk() && msx_machine_disk(_f->m, _drive)->write_protected;
        }
        return EmuWindow::commandChecked(id);
    }

protected:
    /* ---- Settings (D-135): the machine's state ---- */

    /* setting `index` as MSX_SET_* */
    int which(int index) const
    {
        int k = 0;
        while (k < MSX_SETTING_COUNT && !isSetting(index, MSX_SETTING_IDS[k])) {
            k++;
        }
        return k;
    }

    virtual int settingValue(int index)
    {
        switch (which(index)) {
        case MSX_SET_MACHINE:   return settingValueOf(index, _f->m->model->id);
        case MSX_SET_JOYSTICK:  return _f->joystick ? 1 : 0;
        case MSX_SET_MAPPER:    return settingValueOf(index, front_mapper_id(_mapper));
        case MSX_SET_MSX_MUSIC: return front_has_msx_music(_f) ? 1 : 0;
        case MSX_SET_FAST_LOAD: return _f->tape_traps ? 1 : 0;
        default:                return (int)_drive;
        }
    }

    virtual void settingChoose(int index, int value)
    {
        switch (which(index)) {
        case MSX_SET_MACHINE:   chooseModel(msx_model_find(settingValueId(index, value))); break;
        case MSX_SET_JOYSTICK:  front_set_joystick(_f, value != 0); break;
        case MSX_SET_MAPPER:    chooseMapper(front_mapper_of(settingValueId(index, value))); break;
        case MSX_SET_MSX_MUSIC: msxMusic(value != 0); break;
        case MSX_SET_FAST_LOAD:
            _f->tape_traps = value != 0;
            msx_machine_set_tape_traps(_f->m, _f->tape_traps);
            break;
        default:                _drive = (unsigned)value; break;
        }
    }

    /* ---- Commands (D-135): what each described one does ---- */

    virtual void bindCommands()
    {
        bindFile("file.open", EMU_FILE_ACTION(RideMsxWindow, open),
                 UI_CONDITION(RideMsxWindow, notDebugging));
        bindFile("cartridge.insert1", EMU_FILE_ACTION(RideMsxWindow, insert1),
                 UI_CONDITION(RideMsxWindow, notDebugging));
        bind("cartridge.eject1", UI_ACTION(RideMsxWindow, eject1),
             UI_CONDITION(RideMsxWindow, canEject1));
        bindFile("cartridge.insert2", EMU_FILE_ACTION(RideMsxWindow, insert2),
                 UI_CONDITION(RideMsxWindow, notDebugging));
        bind("cartridge.eject2", UI_ACTION(RideMsxWindow, eject2),
             UI_CONDITION(RideMsxWindow, canEject2));
        bindFile("tape.new", EMU_FILE_ACTION(RideMsxWindow, newTape));
        bindFile("tape.insert", EMU_FILE_ACTION(RideMsxWindow, insertTape));
        bindFile("tape.saveAs", EMU_FILE_ACTION(RideMsxWindow, saveTape),
                 UI_CONDITION(RideMsxWindow, tapeTakesSaves));
        bind("tape.rewind", UI_ACTION(RideMsxWindow, rewind), UI_CONDITION(RideMsxWindow, hasTape));
        bind("tape.browse", UI_ACTION(RideMsxWindow, browse), UI_CONDITION(RideMsxWindow, hasTape));
        bind("tape.eject", UI_ACTION(RideMsxWindow, ejectTape),
             UI_CONDITION(RideMsxWindow, tapeIn));
        bind("disk.interface", UI_ACTION(RideMsxWindow, diskInterface),
             UI_CONDITION(RideMsxWindow, canPlugDisk));
        bindFile("disk.insert", EMU_FILE_ACTION(RideMsxWindow, insertDisk),
                 UI_CONDITION(RideMsxWindow, canInsertDisk));
        bind("disk.eject", UI_ACTION(RideMsxWindow, ejectDisk),
             UI_CONDITION(RideMsxWindow, hasDisk));
        bindFile("disk.saveAs", EMU_FILE_ACTION(RideMsxWindow, saveDisk),
                 UI_CONDITION(RideMsxWindow, hasDisk));
        bind("disk.writeProtect", UI_ACTION(RideMsxWindow, writeProtect),
             UI_CONDITION(RideMsxWindow, hasDisk));
    }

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

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_cstr(out, "ride-msx - ");
        front_describe(_f, out);
    }

    /* interlaced, the picture's rows are the two fields' */
    virtual int screenLines() { return (int)msx_machine_picture_height(_f->m); }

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
    void chooseModel(const MsxModel *model)
    {
        CoreError err;
        bool audio;
        if (model == _f->m->model) {
            return;
        }
        audio = releaseAudio();
        if (!front_make_machine(_f, model, &err)) {
            showError("Model", err);
        }
        adoptMachine(&_f->m->sound, MSX_CPU_HZ, msx_machine_frame_tstates(_f->m), audio);
        showTitle();
    }

    void chooseMapper(MsxMapper mapper)
    {
        CoreError err;
        _mapper = mapper;
        if (!front_set_mapper(_f, 0, mapper, &err)) {
            showError("Mapper", err);
        }
        showTitle();
    }

    void msxMusic(bool in)
    {
        CoreError err;
        if (!front_msx_music(_f, in, &err)) {
            showError("MSX-MUSIC", err);
        }
        showTitle();
    }

    /* ---- Files ------------------------------------------------------------ */

    void open(const char *path, const char *entry)
    {
        CoreError err;
        if (!front_open(_f, path, entry, _mapper, false, &err)) {
            showError("Open", err);
        }
        showTitle();
    }

    void insert(unsigned slot, const char *path, const char *entry)
    {
        CoreError err;
        if (!front_open_cartridge(_f, slot, path, entry, slot == 0 ? _mapper : MSX_MAPPER_GUESS,
                                  &err)) {
            showError("Insert cartridge", err);
        }
        showTitle();
    }

    void insert1(const char *path, const char *entry) { insert(0, path, entry); }
    void insert2(const char *path, const char *entry) { insert(1, path, entry); }

    void insertTape(const char *path, const char *entry)
    {
        CoreError err;
        if (!front_open_tape(_f, path, entry, false, &err)) {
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
    void newTape(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_new_tape(_f, path, &err)) {
            showError("New tape", err);
        }
        showTitle();
    }

    void saveTape(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_save_tape(_f, path, &err)) {
            showError("Save tape as", err);
        }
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

    void insertDisk(const char *path, const char *entry)
    {
        CoreError err;
        if (!front_insert_disk(_f, _drive, path, entry, &err)) {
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

    void saveDisk(const char *path, const char *entry)
    {
        CoreError err;
        CORE_UNUSED(entry);
        if (!front_save_disk(_f, _drive, path, &err)) {
            showError("Save disk as", err);
        }
    }

    void writeProtect()
    {
        Disk *disk = msx_machine_disk(_f->m, _drive);
        disk->write_protected = !disk->write_protected;
    }

    void eject(unsigned slot)
    {
        front_eject(_f, slot);
        showTitle();
    }

    void eject1() { eject(0); }
    void eject2() { eject(1); }
};

bool window_check(Front *front)
{
    EmuWindow *app = new RideMsxWindow(front);
    bool ok = app->startHeadless(0, NULL);
    app->stop();
    delete app;
    return ok;
}

int window_run(Front *front)
{
    EmuWindow *app = new RideMsxWindow(front);   /* its picture is too big for the stack */
    int result = app->run(0, NULL);
    delete app;
    return result;
}
