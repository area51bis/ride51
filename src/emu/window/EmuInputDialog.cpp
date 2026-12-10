/*
 * emu/window/EmuInputDialog.cpp - Options ▸ Input... (see EmuInputDialog.h).
 */
#include "emu/window/EmuInputDialog.h"

#include "ui/UIScreen.h"
#include "ui/widgets/UIButton.h"
#include "ui/widgets/UIGrid.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UITabControl.h"

/* How often the gamepads are read while a mapping waits. */
static const unsigned POLL_MS = 15;
/* The characters a mapping's button has room for ("Gamepad 1: D-pad →"). */
static const int MAPPING_CHARS = 18;
static const char MAP_COMMAND[] = "input.map";
static const char DEFAULT_COMMAND[] = "input.default";

class EmuInputDialog::MappingButton : public UIButton {
public:
    MappingButton(EmuInputDialog *dialog, int controller, int button, int slot)
        : UIButton("", MAP_COMMAND), _dialog(dialog), _controller(controller),
          _button(button), _slot(slot)
    {
    }
    int controller() const { return _controller; }
    int button() const { return _button; }
    int slot() const { return _slot; }

    virtual UISize preferredSize() const
    {
        UISize s = UIButton::preferredSize();
        const UILook *l = look();
        if (l != NULL && s.w < l->charWidth() * (MAPPING_CHARS + 2)) {
            s.w = l->charWidth() * (MAPPING_CHARS + 2);
        }
        return s;
    }

    /* Waiting: every key is the mapping (Esc: none). Else Delete or Backspace clears it. */
    virtual bool onKey(const UIKeyEvent &e)
    {
        EmuMapping m = { EMU_MAPPING_NONE, 0, 0 };
        if (_dialog->_waiting == this) {
            if (e.scancode == PLAT_SCANCODE_ESCAPE) {
                _dialog->stopWaiting();
            } else {
                m.kind = EMU_MAPPING_KEY;
                m.code = (uint8_t)e.scancode;
                _dialog->choose(this, m);
            }
            return true;
        }
        if ((e.scancode == PLAT_SCANCODE_DELETE || e.scancode == PLAT_SCANCODE_BACKSPACE) &&
            !(e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT | PLAT_MOD_SHIFT))) {
            _dialog->choose(this, m);
            return true;
        }
        return UIButton::onKey(e);
    }

private:
    EmuInputDialog *_dialog;
    int             _controller, _button, _slot;
};

EmuInputDialog::EmuInputDialog(EmuInput *input)
    : UIDialog("Input"), _input(input), _tabs(new UITabControl()),
      _prompt(new UILabel("")), _waiting(NULL), _poll(this)
{
    core_array_init(&_buttons, sizeof(MappingButton *));
    for (int c = 0; c < emu_input_count(input); c++) {
        const EmuController *controller = emu_input_controller(input, c);
        UIGrid *grid = new UIGrid();
        for (int k = 0; k < EMU_INPUT_MAPPINGS; k++) {
            CoreStrBuf title;
            core_strbuf_init(&title);
            core_strbuf_append_fmt(&title, "Mapping %d", k + 1);
            grid->add(new UILabel(core_strbuf_cstr(&title)), 0, k + 1);
            core_strbuf_fini(&title);
        }
        for (int i = 0; i < controller->count; i++) {
            grid->add(new UILabel(controller->buttons[i].label), i + 1, 0);
            for (int k = 0; k < EMU_INPUT_MAPPINGS; k++) {
                MappingButton *b = new MappingButton(this, c, i, k);
                grid->add(b, i + 1, k + 1);
                *static_cast<MappingButton **>(core_array_push(&_buttons)) = b;
            }
        }
        _tabs->addTab(controller->label, grid);
    }
    add(_tabs, 1);
    add(_prompt);
    addLeftButton(new UIButton("&Default", DEFAULT_COMMAND));
    addButton(new UIButton("OK", UI_COMMAND_OK))->setDefault(true);
    addButton(new UIButton("Cancel", UI_COMMAND_CANCEL));
    showMappings();
}

EmuInputDialog::~EmuInputDialog()
{
    core_array_fini(&_buttons);
}

UIButton *EmuInputDialog::mappingButton(int controller, int button, int slot) const
{
    for (size_t i = 0; i < _buttons.count; i++) {
        MappingButton *b = *CORE_ARRAY_AT(&_buttons, MappingButton *, i);
        if (b->controller() == controller && b->button() == button && b->slot() == slot) {
            return b;
        }
    }
    return NULL;
}

void EmuInputDialog::showMappings()
{
    CoreStrBuf text;
    core_strbuf_init(&text);
    for (size_t i = 0; i < _buttons.count; i++) {
        MappingButton *b = *CORE_ARRAY_AT(&_buttons, MappingButton *, i);
        core_strbuf_clear(&text);
        if (b == _waiting) {
            core_strbuf_append_cstr(&text, "...");
        } else {
            emu_mapping_describe(emu_input_mapping(_input, b->controller(), b->button(),
                                                   b->slot()),
                                 &text);
        }
        b->setLabel(core_strbuf_cstr(&text));
    }
    core_strbuf_fini(&text);
}

void EmuInputDialog::wait(MappingButton *b)
{
    CoreStrBuf text;
    EmuMapping ignored;
    const EmuController *controller = emu_input_controller(_input, b->controller());
    _waiting = b;
    emu_input_poll(_input);
    while (emu_input_take_press(_input, &ignored)) {   /* only what is pressed from now */
    }
    core_strbuf_init(&text);
    core_strbuf_append_fmt(&text, "%s, %s: press a key or a gamepad control (Esc: none)",
                           controller->label, controller->buttons[b->button()].label);
    _prompt->setText(core_strbuf_cstr(&text));
    core_strbuf_fini(&text);
    showMappings();
    if (screen() != NULL) {
        _poll.start(screen()->loop(), POLL_MS, true);
    }
}

void EmuInputDialog::stopWaiting()
{
    _waiting = NULL;
    _poll.stop();
    _prompt->setText("");
    showMappings();
}

void EmuInputDialog::choose(MappingButton *b, EmuMapping mapping)
{
    emu_input_set_mapping(_input, b->controller(), b->button(), b->slot(), mapping);
    stopWaiting();
}

void EmuInputDialog::onTimer(UITimer &timer)
{
    EmuMapping m;
    CORE_UNUSED(timer);
    emu_input_poll(_input);
    if (_waiting != NULL && emu_input_take_press(_input, &m)) {
        choose(_waiting, m);
    }
}

bool EmuInputDialog::onNotify(const UINotification &n)
{
    if (n.kind == UI_NOTIFY_COMMAND && n.command == UICommandId(MAP_COMMAND)) {
        wait(static_cast<MappingButton *>(n.source));
        return true;
    }
    if (n.kind == UI_NOTIFY_COMMAND && n.command == UICommandId(DEFAULT_COMMAND)) {
        stopWaiting();
        emu_input_reset(_input, _tabs->current());
        showMappings();
        return true;
    }
    if (n.kind == UI_NOTIFY_COMMAND) {
        stopWaiting();   /* OK, Cancel */
    }
    return UIDialog::onNotify(n);
}
