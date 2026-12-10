/*
 * apps/sms51/app/window.cpp - The Master System emulator standalone
 * (D-051): an EmuWindow (the screen, the common commands and the running)
 * with the Master System's picture and pad 1.
 *
 *   File       Open... (a cartridge, or a ZIP archive of one: the machine
 *              switched on again), Exit
 *   Machine    Capture keyboard (Ctrl+Alt+G), Pause, Reset; Model (Master
 *              System, PAL, II, II PAL, Japan: switched on at once); BIOS
 *              (boot through the model's, the user's: switched on again);
 *              Light Phaser (None, Port 1, Port 2: the mouse aims, its left
 *              button the trigger)
 *   Cartridge  Insert..., Eject; Mapper (Automatic, the mapper guessed;
 *              None, Sega, Codemasters, Korean: the cartridge reopened
 *              with it)
 *   Card       Insert..., Eject (the models with the card slot)
 *   Options    Sound, Full speed
 *   View       Style, Theme
 *   Status     Right Ctrl Menu, Ctrl+Alt+G Capture, Pause, Exit
 * Each change of a medium switches the machine on again, as one must; a
 * cartridge's RAM is kept when it is taken out (front_flush_save). While a
 * debugger drives the machine, what switches it on again or makes it anew
 * (Open, the cartridge's and the card's commands, Model, BIOS, Mapper) and
 * Reset and Pause are its. The
 * title says the cartridge and its mapper, and whether it was guessed, and
 * the card.
 *
 * Keys by position (front_key) to the controllers (Options ▸ Input...: by default the
 * arrows, Z and X pad 1, the keypad pad 2, Return the pause button; and the gamepads);
 * Right Ctrl is never the machine's.
 */
#include "sms51.h"

#include "core/path.h"
#include "emu/window/EmuWindow.h"
#include "ui/widgets/UIFileDialog.h"
#include "ui/widgets/UIMenuBar.h"

#include <string.h>

class Sms51Window : public EmuWindow {
public:
    explicit Sms51Window(Front *front)
        : EmuWindow("sms51", &front->o->common, &front->m->sound, &front->audio,
                    front->m->model->cpu_hz, sms_machine_frame_tstates(front->m), false),
          _f(front), _mapper(front->o->mapper)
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
            return _f->m->model == sms_model_at((unsigned)c->value);
        }
        if ((c = findChoice(id, MAPPERS, CORE_ARRAY_COUNT(MAPPERS))) != NULL) {
            return _mapper == (SmsMapper)c->value;
        }
        if ((c = findChoice(id, PHASERS, CORE_ARRAY_COUNT(PHASERS))) != NULL) {
            return _f->phaser == c->value;
        }
        if (id == UICommandId("machine.bios")) {
            return _f->bios;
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
    virtual EmuTime machineNow() { return sms_machine_now(_f->m); }

    virtual void machineReset() { sms_machine_reset(_f->m); }

    virtual bool machineRun(EmuTime target, int *result)
    {
        CORE_UNUSED(result);
        sms_machine_run(_f->m, target);
        return true;   /* it runs until it is switched off */
    }

    virtual void buildInterface()
    {
        UIMenuBar *bar = new UIMenuBar(&commands());
        UIMenu *file = new UIMenu("&File");
        UIMenu *machine = new UIMenu("&Machine");
        UIMenu *cartridge = new UIMenu("&Cartridge");
        UIMenu *card = new UIMenu("C&ard");
        addCommand("file.open", "&Open...", UIShortcut(), UI_ACTION(Sms51Window, open),
                   UI_CONDITION(Sms51Window, notDebugging));
        addCommand("machine.bios", "&BIOS", UIShortcut(), UI_ACTION(Sms51Window, bios),
                   UI_CONDITION(Sms51Window, notDebugging));
        addCommand("cartridge.insert", "&Insert...", UIShortcut(),
                   UI_ACTION(Sms51Window, insertCartridge),
                   UI_CONDITION(Sms51Window, notDebugging));
        addCommand("cartridge.eject", "&Eject", UIShortcut(),
                   UI_ACTION(Sms51Window, ejectCartridge), UI_CONDITION(Sms51Window, hasCartridge));
        addCommand("card.insert", "&Insert...", UIShortcut(), UI_ACTION(Sms51Window, insertCard),
                   UI_CONDITION(Sms51Window, hasCardSlot));
        addCommand("card.eject", "&Eject", UIShortcut(), UI_ACTION(Sms51Window, ejectCard),
                   UI_CONDITION(Sms51Window, hasCard));
        file->addCommand("file.open");
        file->addSeparator();
        file->addCommand("app.exit");
        addMachineItems(machine);
        machine->addSeparator();
        machine->addSubmenu(choiceMenu("M&odel", MODELS, CORE_ARRAY_COUNT(MODELS)));
        machine->addCommand("machine.bios");
        machine->addSubmenu(choiceMenu("Light &Phaser", PHASERS, CORE_ARRAY_COUNT(PHASERS)));
        cartridge->addCommand("cartridge.insert");
        cartridge->addCommand("cartridge.eject");
        cartridge->addSeparator();
        cartridge->addSubmenu(choiceMenu("&Mapper", MAPPERS, CORE_ARRAY_COUNT(MAPPERS)));
        card->addCommand("card.insert");
        card->addCommand("card.eject");
        bar->addMenu(file);
        bar->addMenu(machine);
        bar->addMenu(cartridge);
        bar->addMenu(card);
        bar->addMenu(createOptionsMenu());
        bar->addMenu(createViewMenu());
        setBars(bar, createStatusBar());
    }

    virtual void titleText(CoreStrBuf *out)
    {
        core_strbuf_append_cstr(out, "sms51 - ");
        front_describe(_f, out);
    }

    virtual void machineDraw()
    {
        if (front_picture_due(_f)) {
            UIImage image;
            front_render(_f, _picture, TMS_PICTURE_WIDTH);
            image.pixels = _picture;
            image.width = TMS_PICTURE_WIDTH;
            image.height = (int)sms_machine_picture_height(_f->m);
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
    static const Choice MODELS[5];
    static const Choice MAPPERS[SMS_MAPPER_COUNT + 1];
    static const Choice PHASERS[3];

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

    /* The machine made again (another model): switched on. */
    void chooseModel(unsigned index)
    {
        if (sms_model_at(index) == _f->m->model) {
            return;
        }
        remake(sms_model_at(index), "Model");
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
        adoptMachine(&_f->m->sound, _f->m->model->cpu_hz, sms_machine_frame_tstates(_f->m),
                     audio);
        showTitle();
        return ok;
    }

    void bios()
    {
        _f->bios = !_f->bios;
        if (!remake(_f->m->model, "BIOS")) {
            _f->bios = !_f->bios;
        }
    }

    void sms() { chooseModel(0); }
    void smsPal() { chooseModel(1); }
    void sms2() { chooseModel(2); }
    void sms2Pal() { chooseModel(3); }
    void smsJp() { chooseModel(4); }

    void chooseMapper(SmsMapper mapper)
    {
        CoreError err;
        _mapper = mapper;
        if (!front_set_mapper(_f, mapper, &err)) {
            showError("Mapper", err);
        }
        showTitle();
    }

    void phaserNone() { front_set_phaser(_f, -1); }
    void phaserPort1() { front_set_phaser(_f, 0); }
    void phaserPort2() { front_set_phaser(_f, 1); }

    void mapperGuess() { chooseMapper(SMS_MAPPER_GUESS); }
    void mapperNone() { chooseMapper(SMS_MAPPER_NONE); }
    void mapperSega() { chooseMapper(SMS_MAPPER_SEGA); }
    void mapperCodemasters() { chooseMapper(SMS_MAPPER_CODEMASTERS); }
    void mapperKorean() { chooseMapper(SMS_MAPPER_KOREAN); }

    /* ---- Files ------------------------------------------------------------ */

    /* A ROM chosen, a ZIP archive's entry picked, opened as `medium`. */
    void openAs(const char *title, SmsMedium medium)
    {
        UIFileDialog dialog(UIFileDialog::MODE_OPEN, title);
        UIString path, entry;
        CoreError err;
        bool ok, zip;
        dialog.addFilter("ROMs and ZIP archives", "*.sms;*.bin;*.zip");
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
        if (!front_open(_f, medium, path.cStr(), zip ? entry.cStr() : NULL, _mapper, &err)) {
            showError(title, err);
        }
        showTitle();
    }

    void open() { openAs("Open", SMS_CARTRIDGE); }
    void insertCartridge() { openAs("Insert cartridge", SMS_CARTRIDGE); }
    void insertCard() { openAs("Insert card", SMS_CARD); }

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

const EmuWindow::Choice Sms51Window::MODELS[5] = {
    { "machine.modelSms", "&Master System", 0, UI_ACTION(Sms51Window, sms) },
    { "machine.modelSmsPal", "Master System (&PAL)", 1, UI_ACTION(Sms51Window, smsPal) },
    { "machine.modelSms2", "Master System &II", 2, UI_ACTION(Sms51Window, sms2) },
    { "machine.modelSms2Pal", "Master System II (P&AL)", 3, UI_ACTION(Sms51Window, sms2Pal) },
    { "machine.modelSmsJp", "Master System (&Japan)", 4, UI_ACTION(Sms51Window, smsJp) },
};

const EmuWindow::Choice Sms51Window::MAPPERS[SMS_MAPPER_COUNT + 1] = {
    { "cartridge.mapperAuto", "&Automatic", SMS_MAPPER_GUESS, UI_ACTION(Sms51Window, mapperGuess) },
    { "cartridge.mapperNone", "&None", SMS_MAPPER_NONE, UI_ACTION(Sms51Window, mapperNone) },
    { "cartridge.mapperSega", "&Sega", SMS_MAPPER_SEGA, UI_ACTION(Sms51Window, mapperSega) },
    { "cartridge.mapperCodemasters", "&Codemasters", SMS_MAPPER_CODEMASTERS,
      UI_ACTION(Sms51Window, mapperCodemasters) },
    { "cartridge.mapperKorean", "&Korean", SMS_MAPPER_KOREAN,
      UI_ACTION(Sms51Window, mapperKorean) },
};

const EmuWindow::Choice Sms51Window::PHASERS[3] = {
    { "machine.phaserNone", "&None", -1, UI_ACTION(Sms51Window, phaserNone) },
    { "machine.phaserPort1", "Port &1", 0, UI_ACTION(Sms51Window, phaserPort1) },
    { "machine.phaserPort2", "Port &2", 1, UI_ACTION(Sms51Window, phaserPort2) },
};

int window_run(Front *front)
{
    EmuWindow *app = new Sms51Window(front);   /* its picture is too big for the stack */
    int result = app->run(0, NULL);
    delete app;
    return result;
}
