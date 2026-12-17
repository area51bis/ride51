/*
 * apps/ride-sms/app/window.cpp - The Sega 8-bit emulator standalone (D-051):
 * an EmuWindow (the screen, the common commands and the running) with the
 * machine's picture, its pads and the SC-3000's keyboard.
 *
 *   File       Open... (a cartridge, or a ZIP archive of one: the machine
 *              switched on again), Exit
 *   Machine    Capture keyboard (Ctrl+Alt+G), Pause, Reset; Model (Master
 *              System, PAL, II, II PAL, Japan; Game Gear, Japan; SG-1000;
 *              SC-3000, PAL; ColecoVision, PAL: switched on at once); BIOS
 *              (boot through the model's, the user's: switched on again; the
 *              models with one but the ColecoVision, which always looks for
 *              its); Light Phaser (None, Port 1, Port 2: the mouse aims, its
 *              left button the trigger; not on a Game Gear, an SG-1000, an
 *              SC-3000 or a ColecoVision); Joystick (an SC-3000's pads on the
 *              host's keys too); Super Game Module (a ColecoVision's: switched
 *              on again)
 *   Cartridge  Insert..., Eject; Mapper (Automatic, the mapper guessed;
 *              None, Sega, Codemasters, Korean; the SG-1000's and SC-3000's
 *              with RAM; the ColecoVision's MegaCart: the cartridge reopened
 *              with it)
 *   Card       Insert..., Eject (the models with the card slot)
 *   Tape       New... (a blank tape), Insert..., Play (the deck's: its
 *              signal on the SC-3000's port B), Rewind, Browse... (where it
 *              goes on from), Save as... (a BIT tape, or blank), Eject: an
 *              SC-3000's (a tape makes the machine one). What the SC-3000
 *              saves on a BIT tape is written back to its file.
 *   Options    Sound, Full speed
 *   View       Style, Theme
 *   Status     Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * as data/emulators/ride-sms.json describes them (D-135): here what each does.
 * Each change of a medium switches the machine on again, as one must (a
 * Game Gear's cartridge makes a Master System a Game Gear of its region, a
 * Master System's runs a Game Gear in its Master System mode); a
 * cartridge's RAM is kept when it is taken out (front_flush_save). While a
 * debugger drives the machine, what switches it on again or makes it anew
 * (Open, the cartridge's and the card's commands, Model, BIOS, Mapper) and
 * Reset and Pause are its. The
 * title says the cartridge and its mapper, and whether it was guessed, and
 * the card.
 *
 * Keys by position (front_key) to the controllers (Options ▸ Input...: by default the
 * arrows, Z and X pad 1, the keypad pad 2, Return the pause button, 0-9, - and = a
 * ColecoVision's keypad 1; and the gamepads), an SC-3000's to its keyboard; Right Ctrl is
 * never the machine's.
 */
#include "ride_sms.h"

#include "emu/window/EmuWindow.h"

#include <string.h>

class RideSmsWindow : public EmuWindow {
public:
    explicit RideSmsWindow(Front *front)
        : EmuWindow("ride-sms", &front->o->common, &front->m->sound, &front->audio,
                    front->m->model->cpu_hz, sms_machine_frame_tstates(front->m), false),
          _f(front), _mapper(front_mapper_of(front_setting_id(front->o, SMS_SET_MAPPER)))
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
            return _f->m->tape.playing;
        }
        return EmuWindow::commandChecked(id);
    }

protected:
    /* ---- Settings (D-135): the machine's state ---- */

    /* setting `index` as SMS_SET_* */
    int which(int index) const
    {
        int k = 0;
        while (k < SMS_SETTING_COUNT && !isSetting(index, SMS_SETTING_IDS[k])) {
            k++;
        }
        return k;
    }

    /* the Game Gear's LCD (its own shader: ride-sms.json), digital; the others on a television */
    virtual Signal screenSignal()
    {
        return strncmp(settingNow("machine"), "gg", 2) == 0 ? SIGNAL_RGB : SIGNAL_COMPOSITE;
    }

    virtual int settingValue(int index)
    {
        switch (which(index)) {
        case SMS_SET_MACHINE:  return settingValueOf(index, _f->m->model->id);
        case SMS_SET_BIOS:     return _f->bios;
        case SMS_SET_PHASER:   return _f->phaser + 1;
        case SMS_SET_JOYSTICK: return _f->joystick;
        case SMS_SET_SGM:      return _f->sgm;
        case SMS_SET_MAPPER:   return settingValueOf(index, front_mapper_id(_mapper));
        default:               return EmuWindow::settingValue(index);
        }
    }

    virtual void settingChoose(int index, int value)
    {
        switch (which(index)) {
        case SMS_SET_MACHINE:  remake(sms_model_find(settingValueId(index, value)), "Model"); break;
        case SMS_SET_BIOS:     bios(); break;
        case SMS_SET_PHASER:   front_set_phaser(_f, value - 1); break;
        case SMS_SET_JOYSTICK: front_set_joystick(_f, value != 0); break;
        case SMS_SET_SGM:
            front_set_sgm(_f, value != 0);
            showTitle();
            break;
        case SMS_SET_MAPPER:   chooseMapper(front_mapper_of(settingValueId(index, value))); break;
        default:               EmuWindow::settingChoose(index, value); break;
        }
    }

    /* The BIOS on the models with one but the ColecoVision (which always looks for its), the
     * Light Phaser where there are two ports, the joystick on an SC-3000, the Super Game
     * Module on a ColecoVision. */
    virtual bool settingEnabled(int index)
    {
        const SmsModel *model = _f->m->model;
        switch (which(index)) {
        case SMS_SET_BIOS:     return notDebugging() && model->bios[0] != '\0' &&
                                      !sms_model_is_coleco(model);
        case SMS_SET_PHASER:   return !model->one_pad && !sms_model_is_tms(model);
        case SMS_SET_JOYSTICK: return sms_model_has_keyboard(model);
        case SMS_SET_SGM:      return notDebugging() && sms_model_is_coleco(model);
        default:               return EmuWindow::settingEnabled(index);
        }
    }

    /* ---- Commands (D-135): what each described one does ---- */

    virtual void bindCommands()
    {
        bindFile("file.open", EMU_FILE_ACTION(RideSmsWindow, open),
                 UI_CONDITION(RideSmsWindow, notDebugging));
        bindFile("cartridge.insert", EMU_FILE_ACTION(RideSmsWindow, insertCartridge),
                 UI_CONDITION(RideSmsWindow, notDebugging));
        bind("cartridge.eject", UI_ACTION(RideSmsWindow, ejectCartridge),
             UI_CONDITION(RideSmsWindow, hasCartridge));
        bindFile("card.insert", EMU_FILE_ACTION(RideSmsWindow, insertCard),
                 UI_CONDITION(RideSmsWindow, hasCardSlot));
        bind("card.eject", UI_ACTION(RideSmsWindow, ejectCard),
             UI_CONDITION(RideSmsWindow, hasCard));
        bindFile("tape.new", EMU_FILE_ACTION(RideSmsWindow, newTape),
                 UI_CONDITION(RideSmsWindow, notDebugging));
        bindFile("tape.insert", EMU_FILE_ACTION(RideSmsWindow, insertTape),
                 UI_CONDITION(RideSmsWindow, notDebugging));
        bind("tape.play", UI_ACTION(RideSmsWindow, play), UI_CONDITION(RideSmsWindow, hasTape));
        bind("tape.rewind", UI_ACTION(RideSmsWindow, rewind), UI_CONDITION(RideSmsWindow, hasTape));
        bind("tape.browse", UI_ACTION(RideSmsWindow, browse), UI_CONDITION(RideSmsWindow, hasTape));
        bindFile("tape.saveAs", EMU_FILE_ACTION(RideSmsWindow, saveTape),
                 UI_CONDITION(RideSmsWindow, tapeTakesSaves));
        bind("tape.eject", UI_ACTION(RideSmsWindow, ejectTape),
             UI_CONDITION(RideSmsWindow, tapeIn));
    }

    virtual EmuTime machineNow() { return sms_machine_now(_f->m); }

    virtual void machineReset() { sms_machine_reset(_f->m); }

    virtual bool machineRun(EmuTime target, int *result)
    {
        CORE_UNUSED(result);
        sms_machine_run(_f->m, target);
        return true;   /* it runs until it is switched off */
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_cstr(out, "ride-sms - ");
        front_describe(_f, out);
    }

    virtual void machineDraw()
    {
        if (front_picture_due(_f)) {
            UIImage image;
            unsigned width, height;
            front_picture_size(_f, &width, &height);
            front_render(_f, _picture, TMS_PICTURE_WIDTH);
            image.pixels = _picture;
            image.width = (int)width;
            image.height = (int)height;
            image.stride = TMS_PICTURE_WIDTH;
            view()->setImage(image);
        }
    }

    virtual EmuTime machinePictureAt() { return sms_machine_picture_at(_f->m); }

    virtual void pictureKey(PlatScancode scancode, bool down)
    {
        front_key(_f, (unsigned)scancode, down);
    }

    virtual void picturePoint(int x, int y) { front_point(_f, x, y); }

    virtual void pictureButtons(unsigned buttons) { front_buttons(_f, buttons); }

private:
    Front    *_f;
    SmsMapper _mapper;     /* what the cartridge is opened with */
    uint32_t  _picture[TMS_PICTURE_WIDTH * TMS_PICTURE_MAX_HEIGHT];

    /* A medium changed switches the machine on again: not while debugging. */
    bool hasCartridge()
    {
        return notDebugging() && sms_machine_medium(_f->m, SMS_CARTRIDGE) != NULL;
    }
    bool hasCard() { return notDebugging() && sms_machine_medium(_f->m, SMS_CARD) != NULL; }
    bool hasCardSlot() { return notDebugging() && _f->m->model->card_slot; }

    /* ---- The SC-3000's tape ---------------------------------------------- */

    bool hasTape() { return tape_loaded(&_f->m->tape); }
    bool tapeIn() { return hasTape() || _f->m->tape_recording; }
    bool tapeTakesSaves() { return _f->m->tape_recording; }

    void play() { sms_machine_play_tape(_f->m, !_f->m->tape.playing); }
    void rewind() { sms_machine_seek_tape(_f->m, 0); }

    /* The block picked is where the tape goes on from. */
    void browse()
    {
        size_t block;
        if (pickTapeBlock(&_f->m->tape, &block)) {
            sms_machine_seek_tape(_f->m, block);
        }
    }

    /* The machine follows what a medium may have made of it (an SC-3000, a Game Gear). */
    void adopt(bool audio)
    {
        adoptMachine(&_f->m->sound, _f->m->model->cpu_hz, sms_machine_frame_tstates(_f->m),
                     audio);
        showTitle();
    }

    void insertTape(const char *path, const char *entry)
    {
        CoreError err;
        bool audio = releaseAudio();   /* a tape may make the machine an SC-3000 */
        if (!front_open_tape(_f, path, entry, &err)) {
            showError("Insert tape", err);
        }
        adopt(audio);
    }

    void newTape(const char *path, const char *entry)
    {
        CoreError err;
        bool audio = releaseAudio();
        CORE_UNUSED(entry);
        if (!front_new_tape(_f, path, &err)) {
            showError("New tape", err);
        }
        adopt(audio);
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

    void ejectTape()
    {
        CoreError err;
        if (!front_eject_tape(_f, &err)) {
            showError("Eject tape", err);
        }
        showTitle();
    }

    /* The machine made again (another model, the BIOS on or off): switched on. False (the
     * old machine kept) if it cannot be, said under `title`. */
    bool remake(const SmsModel *model, const char *title)
    {
        CoreError err;
        bool audio = releaseAudio(), ok = front_make_machine(_f, model, &err);
        if (!ok) {
            showError(title, err);
        }
        adopt(audio);
        return ok;
    }

    void bios()
    {
        _f->bios = !_f->bios;
        if (!remake(_f->m->model, "BIOS")) {
            _f->bios = !_f->bios;
        }
    }

    void chooseMapper(SmsMapper mapper)
    {
        CoreError err;
        _mapper = mapper;
        if (!front_set_mapper(_f, mapper, &err)) {
            showError("Mapper", err);
        }
        showTitle();
    }

    /* ---- Files ------------------------------------------------------------ */

    /* A ROM (a ZIP archive's entry) opened as `medium`. */
    void openAs(const char *title, SmsMedium medium, const char *path, const char *entry)
    {
        CoreError err;
        bool audio = releaseAudio();   /* a Game Gear's cartridge may make the machine anew */
        if (!front_open(_f, medium, path, entry, _mapper, &err)) {
            showError(title, err);
        }
        adopt(audio);
    }

    void open(const char *path, const char *entry) { openAs("Open", SMS_CARTRIDGE, path, entry); }
    void insertCartridge(const char *path, const char *entry)
    {
        openAs("Insert cartridge", SMS_CARTRIDGE, path, entry);
    }
    void insertCard(const char *path, const char *entry)
    {
        openAs("Insert card", SMS_CARD, path, entry);
    }

    void eject(SmsMedium medium)
    {
        CoreError err;
        if (!front_eject(_f, medium, &err)) {
            showError("Eject", err);
        }
        showTitle();
    }

    void ejectCartridge() { eject(SMS_CARTRIDGE); }
    void ejectCard() { eject(SMS_CARD); }
};

bool window_check(Front *front)
{
    EmuWindow *app = new RideSmsWindow(front);
    bool ok = app->startHeadless(0, NULL);
    app->stop();
    delete app;
    return ok;
}

int window_run(Front *front)
{
    EmuWindow *app = new RideSmsWindow(front);   /* its picture is too big for the stack */
    int result = app->run(0, NULL);
    delete app;
    return result;
}
