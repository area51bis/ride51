#include "ide/debug/IDEScreenPanel.h"

#include "ide/config/IDESettingsSchema.h"
#include "ui/dock/UIDockArea.h"
#include "ui/dock/UIDockGroup.h"
#include "ui/widgets/UIBox.h"
#include "ui/widgets/UITextButton.h"

#include <string.h>

/* The machine settings of each platform the row shows, at most MAX_CHOICES each. */
static const struct {
    const char *platform;
    const char *key;
    UIIcon      icon;   /* before its combo (its name: the tooltip) */
} CHOICES[] = {
    { "msdos", "dos.cpu", UI_ICON_CPU },
    { "msdos", "dos.mhz", UI_ICON_CLOCK },
    { "zxspectrum", "zx.machine", UI_ICON_MACHINE },
    { "zxspectrum", "zx.roms", UI_ICON_ROM },
    { "zx81", "zx81.machine", UI_ICON_MACHINE },
    { "zx80", "zx80.machine", UI_ICON_MACHINE },
    { "amstradcpc", "cpc.machine", UI_ICON_MACHINE },
    { "amstradcpc", "cpc.crtc", UI_ICON_CPU },
    { "msx", "msx.machine", UI_ICON_MACHINE },
    { "sms", "sms.machine", UI_ICON_MACHINE },
    { "gg", "gg.machine", UI_ICON_MACHINE },
    { "sg1000", "sg1000.machine", UI_ICON_MACHINE },
    { "coleco", "coleco.machine", UI_ICON_MACHINE },
    { "nes", "nes.machine", UI_ICON_MACHINE },
    { "c64", "c64.machine", UI_ICON_MACHINE },
    { "atari", "atari.machine", UI_ICON_MACHINE },
    { "snes", "snes.machine", UI_ICON_MACHINE },
    { "megadrive", "md.machine", UI_ICON_MACHINE },
    { "gb", "gb.machine", UI_ICON_MACHINE },
};

IDEScreenPanel::IDEScreenPanel()
    : UIDockPanel("screen", "Sc&reen", UI_DOCK_RIGHT), _view(new UIPictureView()),
      _listener(NULL), _session(NULL), _fitted(0, 0), _workspace(NULL), _shown(false),
      _shownTarget(-1)
{
    UIBox *body = new UIBox(UI_VERTICAL, UI_SPACING_NONE);
    UIBox *row = new UIBox(UI_HORIZONTAL, UI_SPACING_RELATED);
    setApart(true);
    _view->setListener(this);
    _view->addPassKey(PLAT_SCANCODE_G, PLAT_MOD_CTRL | PLAT_MOD_ALT);   /* the capture */
    /* tools as icons, the settings' names in their tooltips; none takes the focus: the keys
     * stay the program's, as a toolbar's */
    UIButton *settings = new UITextButton("Settings...", "run.editConfigurations");
    settings->setIcon(UI_ICON_SETTINGS);
    settings->setFocusable(false);
    for (int i = 0; i < MAX_CHOICES; i++) {
        _choices[i].info = NULL;
        _choices[i].combo = new UIComboBox();
        _choices[i].combo->setFocusable(false);
        _choices[i].icon = new UILabel("", _choices[i].combo);
        _choices[i].pair = new UIBox(UI_HORIZONTAL, UI_SPACING_NONE);   /* its icon by it */
        _choices[i].pair->add(_choices[i].icon, 0);
        _choices[i].pair->add(_choices[i].combo, 0);
        row->add(_choices[i].pair, 0);
    }
    row->addStretch(1);
    row->add(settings, 0);
    body->add(row, 0);
    body->add(_view, 1);
    setContent(body);
    showChoices();
}

IDEScreenPanel::~IDEScreenPanel()
{
    setWorkspace(NULL);
}

void IDEScreenPanel::setWorkspace(IDEWorkspace *workspace)
{
    if (_workspace != NULL) {
        _workspace->removeListener(this);
    }
    _workspace = workspace;
    if (_workspace != NULL) {
        _workspace->addListener(this);
    }
    showChoices();
}

UIComboBox *IDEScreenPanel::choice(const char *key) const
{
    for (int i = 0; i < MAX_CHOICES; i++) {
        if (_choices[i].info != NULL && strcmp(_choices[i].info->key, key) == 0) {
            return _choices[i].combo;
        }
    }
    return NULL;
}

void IDEScreenPanel::started()
{
    _fitted = UISize(0, 0);
    _shown = true;
    _shownTarget = _workspace != NULL ? _workspace->active(IDE_LIST_TARGET) : -1;
    _shownPlatform.set(_workspace != NULL ? _workspace->platform() : "");
    showChoices();
}

bool IDEScreenPanel::followsTarget() const
{
    return !_shown || _workspace == NULL ||
           (_workspace->active(IDE_LIST_TARGET) == _shownTarget &&
            _shownPlatform.equals(_workspace->platform()));
}

/* The platform's settings (made again when the platform changed), each showing its value. */
void IDEScreenPanel::showChoices()
{
    bool follows = followsTarget();
    for (int i = 0; i < MAX_CHOICES; i++) {
        _choices[i].combo->setEnabled(follows);
    }
    if (!follows) {
        return;
    }
    const char       *platform = _workspace != NULL ? _workspace->platform() : "";
    IDEResolvedConfig config;
    int               n = 0;
    if (_workspace != NULL) {
        _workspace->resolve(&config);
    }
    if (!_platform.equals(platform)) {
        _platform.set(platform);
        for (size_t k = 0; k < CORE_ARRAY_COUNT(CHOICES); k++) {
            const IDESettingInfo *info = IDESettingsSchema::find(CHOICES[k].key);
            if (strcmp(CHOICES[k].platform, platform) != 0 || info == NULL || n == MAX_CHOICES) {
                continue;
            }
            Choice &c = _choices[n++];
            c.info = info;
            c.icon->setIcon(CHOICES[k].icon);
            c.icon->setText(info->label);
            c.combo->setTooltip(info->label);
            c.combo->clearItems();
            c.values.clear();
            for (const IDESettingValue *v = info->values; v != NULL && v->value; v++) {
                c.combo->addItem(v->label);
                c.values.add(v->value);
            }
        }
        for (int i = n; i < MAX_CHOICES; i++) {
            _choices[i].info = NULL;
        }
        for (int i = 0; i < MAX_CHOICES; i++) {
            _choices[i].pair->setVisible(_choices[i].info != NULL);
        }
    }
    for (int i = 0; i < MAX_CHOICES && _workspace != NULL; i++) {
        if (_choices[i].info != NULL) {
            _choices[i].combo->setSelected(
                _choices[i].values.find(config.string(_choices[i].info->key)));
        }
    }
}

void IDEScreenPanel::workspaceChanged(IDEWorkspace &workspace, unsigned what)
{
    CORE_UNUSED(workspace);
    if (what & IDE_WORKSPACE_PROJECT) {
        _shownTarget = -2;   /* the program shown is no target of this project's */
    }
    showChoices();
}

/* A setting chosen in the row: written, and the program started again with it (the listener). */
bool IDEScreenPanel::onNotify(const UINotification &n)
{
    for (int i = 0; i < MAX_CHOICES && n.kind == UI_NOTIFY_CHANGED; i++) {
        Choice &c = _choices[i];
        if (n.source == c.combo && c.info != NULL && _workspace != NULL) {
            int       k = c.combo->selected();
            CoreError err;
            core_error_clear(&err);
            if (k >= 0 && _workspace->setSetting(c.info->key, c.values.at(k).cStr(), &err) &&
                _session != NULL && _session->active() && _listener != NULL) {
                _listener->screenSettingChanged();
            }
            return true;
        }
    }
    return UIDockPanel::onNotify(n);
}

void IDEScreenPanel::update(IDEDebugSession &session)
{
    RdpScreenFrame  frame;
    const uint32_t *pixels = session.currentFrame(&frame);
    UIImage         image;
    _session = &session;
    if (pixels != NULL && frame.width > 0 && frame.height > 0) {
        image.pixels = pixels;
        image.width = (int)frame.width;
        image.height = (int)frame.height;
        image.stride = (int)session.frameStride();
        image.aspectW = (int)frame.aspect_w;
        image.aspectH = (int)frame.aspect_h;
    }
    _view->setPointerHidden(pixels != NULL && (frame.flags & RDP_SCREEN_POINTER_HIDDEN));
    _view->setImage(image);
    UISize natural = _view->naturalSize();
    if (natural.w > 0 && (natural.w != _fitted.w || natural.h != _fitted.h) && group() != NULL) {
        UISize all = content()->size(), view = _view->size();   /* (the controls' row) */
        group()->area()->fitPanel(this, UISize(natural.w + all.w - view.w,
                                               natural.h + all.h - view.h));
        _fitted = natural;
    }
}

void IDEScreenPanel::send(const RdpInput &input)
{
    if (_session != NULL && _session->hasScreen()) {
        _session->input(&input, 1);
    }
}

static RdpInput inputOf(RdpInputKind kind)
{
    RdpInput in;
    memset(&in, 0, sizeof(in));
    in.kind = (uint8_t)kind;
    return in;
}

void IDEScreenPanel::pictureKey(PlatScancode scancode, bool down)
{
    RdpInput in = inputOf(down ? RDP_INPUT_KEY_DOWN : RDP_INPUT_KEY_UP);
    in.scancode = (uint16_t)scancode;
    send(in);
}

void IDEScreenPanel::pictureKeyRepeat(PlatScancode scancode)
{
    RdpInput in = inputOf(RDP_INPUT_KEY_REPEAT);
    in.scancode = (uint16_t)scancode;
    send(in);
}

void IDEScreenPanel::pictureMotion(int dx, int dy, int width, int height)
{
    RdpInput in = inputOf(RDP_INPUT_MOTION);
    in.dx = (int16_t)CORE_CLAMP(dx, -32768, 32767);
    in.dy = (int16_t)CORE_CLAMP(dy, -32768, 32767);
    in.width = (uint16_t)CORE_CLAMP(width, 0, 65535);
    in.height = (uint16_t)CORE_CLAMP(height, 0, 65535);
    send(in);
}

void IDEScreenPanel::pictureButtons(unsigned buttons)
{
    RdpInput in = inputOf(RDP_INPUT_BUTTONS);
    in.buttons = (uint8_t)buttons;
    send(in);
}
