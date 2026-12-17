#include "ui/UIApplication.h"

#include "app/config_store.h"
#include "app/dirs.h"
#include "core/alloc.h"
#include "core/png.h"
#include "core/log.h"
#include "core/path.h"
#include "core/str.h"
#include "ui/UIClipboard.h"
#include "ui/UIFont.h"
#include "ui/modern/UIModernLook.h"
#include "ui/modern/UIModernIcons.h"
#include "ui/retro/UIRetroIcons.h"
#include "ui/modern/UIPixelFont.h"
#include "ui/modern/UIPixelSurface.h"
#include "ui/retro/UICellSurface.h"
#include "ui/retro/UIRetroLook.h"
#include "ui/widgets/UIMessageBox.h"

#include <stdio.h>
#include <string.h>

/* A command of this application: an action, or a theme to switch to. */
struct UIApplication::Binding {
    UICommandId            id;        /* refers to the command table's copy */
    UIApplication::Action    action;    /* NULL for a choice */
    UIApplication::Condition enabled;   /* NULL = always */
    UIApplication::Choice    choice;    /* what it chooses (a theme, a style...); CHOICE_NONE */
    int                    value;     /* the theme's registry index, the UIStyle, the zoom,
                                       * the font's index in _fontChoices, the font's size */
};

/* A panel in a window of the system: the window (none when headless), its
 * surface and screen, and the group that fills the screen's root (NULL
 * once closed: it goes at the next frame, with its empty group). */
struct UIApplication::ExtraWindow {
    PlatWindow  *window;
    UISurface   *surface;
    UIScreen    *screen;
    UIDockGroup *group;
    PlatCursor   cursor;
};

/* The root of a panel's window: its one child fills it. */
class UIFillRoot : public UIWidget {
public:
    virtual void layout()
    {
        if (firstChild()) {
            firstChild()->setRect(localRect());
        }
    }
};

struct UIApplication::TimerBinding {
    UIApplication        *app;
    UIApplication::Action action;
    AppTimerId            id;
    bool                  repeat;
};

UIApplication::UIApplication(const char *name, const char *title)
    : _name(name), _title(title), _columns(80), _rows(25), _maximized(false), _gpu(false),
      _shown(NULL), _window(NULL),
      _font(NULL),
      _pixelFont(NULL), _fontFace(NULL), _fontSize(UIPixelFont::DEFAULT_SIZE), _fontIndex(0),
      _scale(1),
      _zoom(ZOOM_AUTO), _style(UI_STYLE_RETRO), _surface(NULL), _look(NULL), _screen(NULL),
      _root(NULL), _clipboard(NULL), _loop(NULL), _themeId(UIThemeRegistry::DEFAULT_THEME),
      _frames(0), _exitCode(0), _displayOpen(false), _cursor(PLAT_CURSOR_ARROW),
      _activeScreen(NULL),
      _captor(NULL), _captureWindow(NULL), _layoutLocked(false), _settingsLocked(false),
      _styleChosen(false), _themeChosen(false), _settingsDoc(NULL), _icons(NULL), _iconCount(0),
      _toolBarShown(true)
{
    memset(&_placement, 0, sizeof _placement);
    core_arena_init(&_settingsArena, 0);
    core_array_init(&_bindings, sizeof(Binding));
    core_array_init(&_extras, sizeof(ExtraWindow *));
    core_array_init(&_timers, sizeof(TimerBinding *));
}

UIApplication::~UIApplication()
{
    stop();
    core_free(_shown);
    core_array_fini(&_bindings);
    core_array_fini(&_extras);
    core_array_fini(&_timers);
    core_arena_fini(&_settingsArena);
}

void UIApplication::setInitialSize(int columns, int rows, bool maximized)
{
    _columns = CORE_MAX(columns, 20);
    _rows = CORE_MAX(rows, 5);
    _maximized = maximized;
}

void UIApplication::setTitle(const char *title)
{
    _title.set(title);
    if (_window) {
        plat_window_set_title(_window, title);
    }
}

/* ---- Lifetime ---------------------------------------------------------- */

UISurface *UIApplication::createSurface(UIStyle style) const
{
    if (style == UI_STYLE_MODERN) {
        return new UIPixelSurface(_pixelFont);
    }
    return new UICellSurface(_font, _scale);
}

void UIApplication::createStyle(UIStyle style, UISurface **surface, UILook **look) const
{
    *surface = createSurface(style);
    if (style == UI_STYLE_MODERN) {
        *look = new UIModernLook(_pixelFont->metrics());
    } else {
        *look = new UIRetroLook();
    }
}

bool UIApplication::start(bool headless, int argc, char **argv)
{
    CoreError err;
    int width, height;

    CORE_VERIFY(!started());
    _scale = 1;
    /* The programs' own files (D-078): without them nothing can be drawn. */
    if (app_fonts_load(&err) != CORE_STATUS_OK || !UIModernIcons::load(&err) ||
        !UIRetroIcons::load(&err) ||
        !UIThemeRegistry::loadBuiltins(&err) || !loadIcon(&err)) {
        core_log_error("ui", "%s", err.message);
        return false;
    }
    if (!headless) {
        if (plat_display_open(&err) != CORE_STATUS_OK) {
            core_log_error("ui", "cannot open the display: %s", err.message);
            return false;
        }
        _displayOpen = true;
        _scale = plat_display_scale();
    }
    _font = new UIFont();
    loadUserThemes();
    loadSettings();
    if (_zoom != ZOOM_AUTO) {
        _scale = _zoom;
    }
    _fontFace = loadFontFace();
    _pixelFont = _fontFace ? new UIPixelFont(_font, _fontFace, _fontSize, _scale)
                           : new UIPixelFont(_font, _scale);
    if (_themes.find(themeId()) < 0) {
        _themeId.set(_themes.id(0));
    }
    createStyle(_style, &_surface, &_look);
    width = _columns * _font->cellWidth() * _scale;
    height = _rows * _font->cellHeight() * _scale;
    if (_placement.width > 0) {
        width = _placement.width * _scale;
        height = _placement.height * _scale;
    }
    if (!headless) {
        PlatWindowDesc desc;
        memset(&desc, 0, sizeof desc);
        desc.title = _title.cStr();
        desc.width = width;
        desc.height = height;
        desc.resizable = true;
        desc.maximized = _placement.width > 0 ? _placement.maximized : _maximized;
        desc.gpu = _gpu;
        _window = plat_window_create(&desc, &err);
        if (!_window) {
            core_log_error("ui", "cannot create the window: %s", err.message);
            return false;
        }
        applyIcon(_window);
        _clipboard = new UIPlatClipboard(_window);
    }
    _surface->resize(width, height);
    _loop = app_loop_create();
    _screen = new UIScreen(_surface, _look, _themes.theme(_themes.find(themeId())));
    _root = new UIAppRoot();
    _screen->setRoot(_root);
    _screen->setCommands(&_commands);
    _screen->setClipboard(_clipboard);
    _screen->setLoop(_loop);
    _screen->setChooserFolder(&_chooserFolder);
    _screen->setGpu(_window != NULL && plat_window_gpu(_window));
    _activeScreen = _screen;
    _root->dock()->setWindowHost(this);
    _root->dock()->setCommands(&_commands);
    if (!onStart(argc, argv)) {
        return false;
    }
    if (_settingsDoc) {
        readSettings(_settingsDoc);
    }
    _settingsDoc = NULL;
    core_arena_reset(&_settingsArena);
    loadLayout();
    return true;
}

void UIApplication::setIcon(const char *name)
{
    CORE_VERIFY(!started());
    _iconName.set(name);
}

/* data/icons/apps/<name>.ico, the programs' own file (D-078). */
bool UIApplication::loadIcon(CoreError *err)
{
    CoreStrBuf file;
    char      *data = NULL;
    size_t     size = 0;
    bool       ok;
    if (_iconName.empty()) {
        return true;
    }
    core_strbuf_init(&file);
    core_strbuf_append_fmt(&file, "apps/%s.ico", _iconName.cStr());
    ok = app_dir_read(APP_DIR_ICONS, core_strbuf_cstr(&file), &data, &size, err) ==
             CORE_STATUS_OK &&
         core_ico_decode(reinterpret_cast<const uint8_t *>(data), size, &_icons, &_iconCount,
                         err) == CORE_STATUS_OK;
    if (!ok && data) {
        core_error_set(err, CORE_STATUS_PARSE_ERROR, "data/icons/%s: %s",
                       core_strbuf_cstr(&file), err->message);
    }
    core_free(data);
    core_strbuf_fini(&file);
    return ok;
}

void UIApplication::applyIcon(PlatWindow *window) const
{
    PlatIcon icons[MAX_ICONS];
    size_t   i, n = CORE_MIN(_iconCount, (size_t)MAX_ICONS);
    for (i = 0; i < n; i++) {
        icons[i].pixels = _icons[i].pixels;
        icons[i].width = _icons[i].width;
        icons[i].height = _icons[i].height;
    }
    if (n > 0) {
        plat_window_set_icon(window, icons, n);
    }
}

void UIApplication::loadUserThemes()
{
    CoreStrBuf dir;
    core_strbuf_init(&dir);
    if (app_dir(APP_DIR_USER_THEMES, NULL, &dir, NULL) == CORE_STATUS_OK) {   /* everyone's */
        _themes.loadDirectory(core_strbuf_cstr(&dir));
    }
    core_strbuf_fini(&dir);
}

int UIApplication::run(int argc, char **argv)
{
    if (!start(false, argc, argv)) {
        stop();
        return 1;
    }
    app_loop_run(_loop, onLoopEvent, onLoopFrame, this);
    stop();
    return _exitCode;
}

bool UIApplication::startHeadless(int argc, char **argv)
{
    return start(true, argc, argv);
}

void UIApplication::stop()
{
    releaseInput();
    if (_screen) {
        saveSettings();
        onStop();
        saveLayout();
        delete _screen;   /* the widgets go before what they refer to; the panels in
                           * windows come back to the dock area, which deletes them */
        _screen = NULL;
        _root = NULL;
        _activeScreen = NULL;
    }
    flushExtras(true);
    while (_timers.count > 0) {
        removeTimer(_timers.count - 1);
    }
    if (_loop) {
        app_loop_destroy(_loop);
        _loop = NULL;
    }
    delete _clipboard;
    delete _look;
    delete _surface;
    delete _pixelFont;
    delete _fontFace;
    delete _font;
    core_pictures_free(_icons, _iconCount);
    _icons = NULL;
    _iconCount = 0;
    _clipboard = NULL;
    _look = NULL;
    _surface = NULL;
    _pixelFont = NULL;
    _fontFace = NULL;
    _font = NULL;
    if (_window) {
        plat_window_destroy(_window);
        _window = NULL;
    }
    if (_displayOpen) {
        plat_display_close();
        _displayOpen = false;
    }
}

void UIApplication::quit(int exitCode)
{
    _exitCode = exitCode;
    if (_loop) {
        app_loop_quit(_loop);
    }
}

void UIApplication::onStop()
{
}

void UIApplication::onCloseRequest()
{
    quit();
}

void UIApplication::onFocusIn()
{
}

void UIApplication::showCursor(PlatWindow *window, UIScreen *screen, PlatCursor *shown)
{
    if (window && screen && screen->cursor() != *shown) {
        *shown = screen->cursor();
        plat_window_set_cursor(window, *shown);
    }
}

/* Events that say the user is in that window: its screen becomes active
 * (the focus event may come late, or not at all from some window
 * managers). */
static bool activates(PlatEventType type)
{
    return type == PLAT_EVENT_FOCUS_IN || type == PLAT_EVENT_MOUSE_DOWN ||
           type == PLAT_EVENT_KEY_DOWN;
}

void UIApplication::onLoopEvent(const PlatEvent *ev, void *user)
{
    UIApplication *app = static_cast<UIApplication *>(user);
    ExtraWindow *x = ev->window ? app->extraOf(ev->window) : NULL;

    if (x) {
        if (!x->group) {
            return;   /* closing */
        }
        if (activates(ev->type)) {
            app->activate(x->screen);
        }
        if (!x->screen->handleEvent(*ev) && ev->type == PLAT_EVENT_CLOSE && x->group &&
            x->group->current()) {
            app->dock()->hidePanel(x->group->current());   /* closes the window */
        }
        showCursor(x->window, x->screen, &x->cursor);
    } else {
        if (activates(ev->type) && ev->window) {
            app->activate(app->_screen);
        }
        if (!app->_screen->handleEvent(*ev) && ev->type == PLAT_EVENT_CLOSE) {
            app->onCloseRequest();
        }
        showCursor(app->_window, app->_screen, &app->_cursor);
    }
    if (ev->type == PLAT_EVENT_FOCUS_IN) {
        app->onFocusIn();
    }
}

void UIApplication::onLoopFrame(void *user)
{
    UIApplication *app = static_cast<UIApplication *>(user);
    app->checkCapture();
    app->flushExtras(false);
    if (app->_window && app->_screen->needsPaint()) {
        app->_screen->render(app->_window);
        app->_frames++;
    }
    app->renderExtras();
}

/* ---- Panels in windows of the system ----------------------------------- */

UIApplication::ExtraWindow *UIApplication::extraOf(const UIDockGroup *group) const
{
    size_t i;
    for (i = 0; group && i < _extras.count; i++) {
        ExtraWindow *x = *CORE_ARRAY_AT(&_extras, ExtraWindow *, i);
        if (x->group == group) {
            return x;
        }
    }
    return NULL;
}

UIApplication::ExtraWindow *UIApplication::extraOf(const PlatWindow *window) const
{
    size_t i;
    for (i = 0; i < _extras.count; i++) {
        ExtraWindow *x = *CORE_ARRAY_AT(&_extras, ExtraWindow *, i);
        if (x->window == window) {
            return x;
        }
    }
    return NULL;
}

int UIApplication::windowCount() const
{
    size_t i;
    int n = 0;
    for (i = 0; i < _extras.count; i++) {
        n += (*CORE_ARRAY_AT(&_extras, ExtraWindow *, i))->group ? 1 : 0;
    }
    return n;
}

void UIApplication::activate(UIScreen *screen)
{
    if (screen) {
        _activeScreen = screen;
        screen->focusCommands().takeStandardCommands(_commands);
    }
}

void UIApplication::activateScreen(UIScreen *screen)
{
    size_t i;
    PlatWindow *window = screen == _screen ? _window : NULL;
    if (!screen || screen == _activeScreen) {
        return;
    }
    for (i = 0; i < _extras.count && !window; i++) {
        ExtraWindow *x = *CORE_ARRAY_AT(&_extras, ExtraWindow *, i);
        window = x->screen == screen && x->group ? x->window : NULL;
    }
    activate(screen);
    if (window) {
        plat_window_activate(window);
    }
}

bool UIApplication::openWindow(UIDockGroup *group, const char *title, UISize size)
{
    ExtraWindow *x;
    UISurface *surface = createSurface(_style);
    PlatWindow *window = NULL;
    UIWidget *root;
    int width = CORE_MAX(size.w, 1) * surface->unitWidth();
    int height = CORE_MAX(size.h, 1) * surface->unitHeight();

    if (_displayOpen) {
        PlatWindowDesc desc;
        CoreError err;
        CoreStrBuf text;
        core_strbuf_init(&text);
        core_strbuf_append_fmt(&text, "%s - %s", title, _title.cStr());
        memset(&desc, 0, sizeof desc);
        desc.title = core_strbuf_cstr(&text);
        desc.width = width;
        desc.height = height;
        desc.resizable = true;
        window = plat_window_create(&desc, &err);
        core_strbuf_fini(&text);
        if (!window) {
            core_log_error("ui", "cannot open a window for a panel: %s", err.message);
            delete surface;
            return false;
        }
        applyIcon(window);
    }
    surface->resize(width, height);
    x = new ExtraWindow;
    x->window = window;
    x->surface = surface;
    x->group = group;
    x->cursor = PLAT_CURSOR_ARROW;
    x->screen = new UIScreen(surface, _look, _screen->theme());
    root = new UIFillRoot();
    x->screen->setRoot(root);
    x->screen->setCommands(&_commands);
    x->screen->setClipboard(_clipboard);
    x->screen->setLoop(_loop);
    x->screen->setChooserFolder(&_chooserFolder);
    activate(_activeScreen);   /* setCommands gave the new screen the standard commands */
    root->addChild(group);
    root->layout();
    core_array_append(&_extras, &x);
    return true;
}

void UIApplication::closeWindow(UIDockGroup *group)
{
    ExtraWindow *x = extraOf(group);
    if (!x) {
        return;
    }
    if (_captor && _captor->screen() == x->screen) {
        releaseInput();
    }
    x->group = NULL;   /* goes at the next frame, with the group */
    if (_activeScreen == x->screen) {
        activate(_screen);
    }
}

PlatWindow *UIApplication::windowOf(const UIScreen *screen) const
{
    size_t i;
    if (screen == _screen) {
        return _window;
    }
    for (i = 0; i < _extras.count; i++) {
        ExtraWindow *x = *CORE_ARRAY_AT(&_extras, ExtraWindow *, i);
        if (x->screen == screen && x->group) {
            return x->window;
        }
    }
    return NULL;
}

/* The widget's place in its window, in pixels. */
static PlatRect pixelArea(const UIWidget *w)
{
    const UISurface *s = w->screen()->surface();
    UIPoint o = w->screenOrigin();
    PlatRect area;
    area.x = o.x * s->unitWidth();
    area.y = o.y * s->unitHeight();
    area.width = w->rect().w * s->unitWidth();
    area.height = w->rect().h * s->unitHeight();
    return area;
}

bool UIApplication::captureInput(UIWidget *w)
{
    UIScreen *s = w ? w->screen() : NULL;
    PlatWindow *window = s ? windowOf(s) : NULL;
    if (!s) {
        return false;
    }
    releaseInput();
    if (window) {
        PlatRect area = pixelArea(w);
        if (!plat_window_capture(window, &area)) {
            return false;
        }
    }
    _captor = w;
    _captureWindow = window;
    s->setInputGrab(w);
    activate(s);
    return true;
}

/* The screen that still holds the captor (it may have gone: then none,
 * and the pointer is not followed). */
UIScreen *UIApplication::captorScreen() const
{
    size_t i;
    if (!_captor) {
        return NULL;
    }
    if (_screen && _screen->inputGrab() == _captor) {
        return _screen;
    }
    for (i = 0; i < _extras.count; i++) {
        ExtraWindow *x = *CORE_ARRAY_AT(&_extras, ExtraWindow *, i);
        if (x->group && x->screen->inputGrab() == _captor) {
            return x->screen;
        }
    }
    return NULL;
}

void UIApplication::releaseInput()
{
    UIScreen *s = captorScreen();
    if (_captureWindow) {
        plat_window_capture(_captureWindow, NULL);
    }
    if (s) {
        s->setInputGrab(NULL);
    }
    _captor = NULL;
    _captureWindow = NULL;
}

void UIApplication::checkCapture()
{
    bool kept = captorScreen() != NULL;
    if (_captor && !kept) {
        _captor = NULL;   /* it went: its screen let it go */
        if (_captureWindow) {
            plat_window_capture(_captureWindow, NULL);
            _captureWindow = NULL;
        }
    } else if (_captor && _captureWindow) {
        PlatRect area = pixelArea(_captor);   /* the window may have changed size */
        plat_window_capture(_captureWindow, &area);
    }
}

UISize UIApplication::windowSize(const UIDockGroup *group)
{
    ExtraWindow *x = extraOf(group);
    return x ? x->surface->sizeUnits() : UISize();
}

bool UIApplication::windowPixels(const UIDockGroup *group, UIPixels *out) const
{
    ExtraWindow *x = extraOf(group);
    PlatFramebuffer fb;
    if (!x || !x->window) {
        return false;
    }
    fb = plat_window_framebuffer(x->window);
    out->data = fb.pixels;
    out->width = fb.width;
    out->height = fb.height;
    out->stride = fb.stride;
    return true;
}

void UIApplication::flushExtras(bool all)
{
    size_t i = 0;
    while (i < _extras.count) {
        ExtraWindow *x = *CORE_ARRAY_AT(&_extras, ExtraWindow *, i);
        if (x->group && !all) {
            i++;
            continue;
        }
        core_array_remove(&_extras, i);
        if (_activeScreen == x->screen) {
            _activeScreen = _screen;
        }
        delete x->screen;   /* its root and the empty group */
        delete x->surface;
        if (x->window) {
            plat_window_destroy(x->window);
        }
        delete x;
    }
}

void UIApplication::renderExtras()
{
    size_t i;
    for (i = 0; i < _extras.count; i++) {
        ExtraWindow *x = *CORE_ARRAY_AT(&_extras, ExtraWindow *, i);
        if (x->window && x->group && x->screen->needsPaint()) {
            x->screen->render(x->window);
        }
    }
}

/* ---- Settings ---------------------------------------------------------- */

enum { SETTINGS_FORMAT = 1 };

static const char *const STYLE_IDS[] = { "retro", "modern" };   /* by UIStyle */

/* A member's string, or NULL. */
static const char *memberString(const CoreJsonValue *obj, const char *key)
{
    const CoreJsonValue *v = core_json_object_get(obj, key);
    return v && v->type == CORE_JSON_STRING ? v->as.string.ptr : NULL;
}

/* A member's integer in [1, 65535], or 0. */
static int memberSize(const CoreJsonValue *obj, const char *key)
{
    const CoreJsonValue *v = core_json_object_get(obj, key);
    return v && v->type == CORE_JSON_NUMBER && v->as.number.is_integer &&
                   v->as.number.integer > 0 && v->as.number.integer <= 65535
               ? (int)v->as.number.integer
               : 0;
}

bool UIApplication::settingsPath(CoreStrBuf *out) const
{
    if (app_dir(APP_DIR_CONFIG, _name.cStr(), out, NULL) != CORE_STATUS_OK) {
        return false;
    }
    core_path_append(out, CORE_STR_LIT("settings.json"));
    return true;
}

/* Before the style and the theme are made: the "ui" member gives them
 * (unless chosen before starting) and the chooser folder; the document is
 * kept for readSettings, after onStart. */
void UIApplication::loadSettings()
{
    CoreStrBuf path;
    AppConfigSpec spec;
    CoreError err;
    const CoreJsonValue *ui;
    size_t i;

    _settingsDoc = NULL;
    core_strbuf_init(&path);
    if (settingsPath(&path)) {
        spec.path = core_strbuf_cstr(&path);
        spec.current_format = SETTINGS_FORMAT;
        spec.migrate = NULL;
        spec.user = NULL;
        spec.keep_invalid = false;
        switch (app_config_load(&spec, &_settingsArena, &_settingsDoc, &err)) {
        case APP_CONFIG_LOADED:
            break;
        case APP_CONFIG_NEWER:
            _settingsLocked = true;
            /* fall through */
        case APP_CONFIG_RECOVERED:
            core_log_warn("ui", "%s", err.message);
            break;
        case APP_CONFIG_DEFAULTS:
        case APP_CONFIG_INVALID:
            break;
        }
    }
    core_strbuf_fini(&path);
    ui = core_json_object_get(_settingsDoc, "ui");
    for (i = 0; i < CORE_ARRAY_COUNT(STYLE_IDS) && !_styleChosen; i++) {
        const char *id = memberString(ui, "style");
        if (id && strcmp(id, STYLE_IDS[i]) == 0) {
            _style = (UIStyle)i;
        }
    }
    if (!_themeChosen) {
        const char *id = memberString(ui, "theme");
        if (id) {
            _themeId.set(id);
        }
    }
    {
        const CoreJsonValue *zoom = core_json_object_get(ui, "zoom");
        if (zoom && zoom->type == CORE_JSON_NUMBER && zoom->as.number.is_integer &&
            zoom->as.number.integer >= ZOOM_AUTO && zoom->as.number.integer <= MAX_ZOOM) {
            _zoom = (int)zoom->as.number.integer;
        }
    }
    {
        const CoreJsonValue *font = core_json_object_get(ui, "font");
        const CoreJsonValue *size = core_json_object_get(font, "size");
        const char *family = memberString(font, "family"), *file = memberString(font, "file");
        _fontFamily.set(family ? family : "");
        _fontFile.set(file ? file : "");
        _fontIndex = (uint32_t)memberSize(font, "face");
        if (size && size->type == CORE_JSON_NUMBER && size->as.number.is_integer &&
            size->as.number.integer >= UIPixelFont::MIN_SIZE &&
            size->as.number.integer <= UIPixelFont::MAX_SIZE) {
            _fontSize = (int)size->as.number.integer;
        }
    }
    {
        const char *folder = memberString(ui, "chooserFolder");
        _chooserFolder.set(folder ? folder : "");
    }
    {
        const CoreJsonValue *bar = core_json_object_get(ui, "toolBar");
        _toolBarShown = !bar || bar->type != CORE_JSON_BOOL || bar->as.boolean;
    }
    {
        const CoreJsonValue *window = core_json_object_get(ui, "window");
        const CoreJsonValue *maximized = core_json_object_get(window, "maximized");
        _placement.width = memberSize(window, "width");
        _placement.height = memberSize(window, "height");
        if (_placement.width == 0 || _placement.height == 0) {
            _placement.width = _placement.height = 0;
        }
        _placement.maximized = maximized && maximized->type == CORE_JSON_BOOL &&
                               maximized->as.boolean;
    }
}

void UIApplication::readSettings(const CoreJsonValue *doc)
{
    CORE_UNUSED(doc);
}

void UIApplication::writeSettings(CoreJsonWriter *w)
{
    CORE_UNUSED(w);
}

void UIApplication::writeSettingsFile(CoreJsonWriter *w, void *user)
{
    UIApplication *app = static_cast<UIApplication *>(user);
    core_json_write_key(w, CORE_STR_LIT("ui"));
    core_json_write_begin_object(w);
    core_json_write_key(w, CORE_STR_LIT("style"));
    core_json_write_string(w, core_str_from_cstr(STYLE_IDS[app->_style]));
    core_json_write_key(w, CORE_STR_LIT("theme"));
    core_json_write_string(w, core_str_from_cstr(app->themeId()));
    core_json_write_key(w, CORE_STR_LIT("zoom"));
    core_json_write_integer(w, app->_zoom);
    core_json_write_key(w, CORE_STR_LIT("font"));
    core_json_write_begin_object(w);
    core_json_write_key(w, CORE_STR_LIT("family"));
    core_json_write_string(w, core_str_make(app->_fontFamily.cStr(), app->_fontFamily.length()));
    core_json_write_key(w, CORE_STR_LIT("size"));
    core_json_write_integer(w, app->_fontSize);
    if (app->_fontFace) {   /* where it was: opened from there next time, without a search */
        core_json_write_key(w, CORE_STR_LIT("file"));
        core_json_write_string(w, core_str_from_cstr(app->_fontFace->path()));
        core_json_write_key(w, CORE_STR_LIT("face"));
        core_json_write_integer(w, (int64_t)app->_fontFace->index());
    }
    core_json_write_end_object(w);
    core_json_write_key(w, CORE_STR_LIT("toolBar"));
    core_json_write_bool(w, app->_toolBarShown);
    core_json_write_key(w, CORE_STR_LIT("chooserFolder"));
    core_json_write_string(w, core_str_make(app->_chooserFolder.cStr(),
                                            app->_chooserFolder.length()));
    if (app->_placement.width > 0) {
        core_json_write_key(w, CORE_STR_LIT("window"));
        core_json_write_begin_object(w);
        core_json_write_key(w, CORE_STR_LIT("width"));
        core_json_write_integer(w, app->_placement.width);
        core_json_write_key(w, CORE_STR_LIT("height"));
        core_json_write_integer(w, app->_placement.height);
        core_json_write_key(w, CORE_STR_LIT("maximized"));
        core_json_write_bool(w, app->_placement.maximized);
        core_json_write_end_object(w);
    }
    core_json_write_end_object(w);
    app->writeSettings(w);
}

void UIApplication::saveSettings()
{
    CoreStrBuf path;
    AppConfigSpec spec;
    CoreError err;

    if (_settingsLocked) {
        return;
    }
    if (_window) {   /* as the user left it, at scale 1 */
        plat_window_placement(_window, &_placement);
        _placement.width = CORE_MAX(_placement.width / _scale, 1);
        _placement.height = CORE_MAX(_placement.height / _scale, 1);
    }
    core_strbuf_init(&path);
    if (settingsPath(&path)) {
        spec.path = core_strbuf_cstr(&path);
        spec.current_format = SETTINGS_FORMAT;
        spec.migrate = NULL;
        spec.user = NULL;
        spec.keep_invalid = false;
        if (app_config_save(&spec, writeSettingsFile, this, &err) != CORE_STATUS_OK) {
            core_log_warn("ui", "cannot save the settings: %s", err.message);
        }
    }
    core_strbuf_fini(&path);
}

/* ---- Dock layout ------------------------------------------------------- */

enum { LAYOUT_FORMAT = 1 };

bool UIApplication::layoutPath(CoreStrBuf *out) const
{
    if (app_dir(APP_DIR_CONFIG, _name.cStr(), out, NULL) != CORE_STATUS_OK) {
        return false;
    }
    core_path_append(out, CORE_STR_LIT("layout.json"));
    return true;
}

void UIApplication::loadLayout()
{
    CoreStrBuf path;
    CoreArena arena;
    AppConfigSpec spec;
    const CoreJsonValue *doc = NULL;
    CoreError err;

    if (dock()->panelCount() == 0) {
        return;
    }
    core_strbuf_init(&path);
    core_arena_init(&arena, 0);
    if (layoutPath(&path)) {
        spec.path = core_strbuf_cstr(&path);
        spec.current_format = LAYOUT_FORMAT;
        spec.migrate = NULL;
        spec.user = NULL;
        spec.keep_invalid = false;
        switch (app_config_load(&spec, &arena, &doc, &err)) {
        case APP_CONFIG_LOADED:
            if (dock()->readLayout(doc) == UI_DOCK_LAYOUT_DEFAULT) {
                _startMessage.set("The saved panel layout could not be used, so the default "
                                  "layout is shown.");
            }
            break;
        case APP_CONFIG_RECOVERED:
            core_log_warn("ui", "%s", err.message);
            _startMessage.set("The saved panel layout was damaged and has been set aside, so "
                              "the default layout is shown.");
            break;
        case APP_CONFIG_NEWER:
            core_log_warn("ui", "%s", err.message);
            _layoutLocked = true;
            break;
        case APP_CONFIG_DEFAULTS:
        case APP_CONFIG_INVALID:   /* not asked for */
            break;
        }
    }
    if (!_startMessage.empty()) {
        app_loop_post(_loop, showStartMessage, this);
    }
    core_arena_fini(&arena);
    core_strbuf_fini(&path);
}

void UIApplication::showStartMessage(void *user)
{
    UIApplication *app = static_cast<UIApplication *>(user);
    if (app->_screen && !app->_startMessage.empty()) {
        app->messageBox("Panels", app->_startMessage.cStr(), UI_MESSAGE_OK);
        app->_startMessage.set("");
    }
}

void UIApplication::writeLayout(CoreJsonWriter *w, void *user)
{
    static_cast<UIApplication *>(user)->dock()->writeLayout(w);
}

void UIApplication::saveLayout()
{
    CoreStrBuf path;
    AppConfigSpec spec;
    CoreError err;

    if (dock()->panelCount() == 0 || _layoutLocked) {
        return;
    }
    core_strbuf_init(&path);
    if (layoutPath(&path)) {
        spec.path = core_strbuf_cstr(&path);
        spec.current_format = LAYOUT_FORMAT;
        spec.migrate = NULL;
        spec.user = NULL;
        if (app_config_save(&spec, writeLayout, this, &err) != CORE_STATUS_OK) {
            core_log_warn("ui", "cannot save the panel layout: %s", err.message);
        }
    }
    core_strbuf_fini(&path);
}

/* ---- Commands ---------------------------------------------------------- */

const UIApplication::Binding *UIApplication::findBinding(UICommandId id) const
{
    size_t i;
    for (i = 0; i < _bindings.count; i++) {
        const Binding *b = CORE_ARRAY_AT(&_bindings, Binding, i);
        if (b->id == id) {
            return b;
        }
    }
    return NULL;
}

UICommandId UIApplication::addCommand(UICommandId id, const char *label, UIShortcut shortcut,
                                      Action action, Condition enabled)
{
    Binding b;
    CORE_VERIFY(action != NULL);
    b.id = _commands.add(id, label, shortcut, this);
    b.action = action;
    b.enabled = enabled;
    b.choice = CHOICE_NONE;
    b.value = 0;
    core_array_append(&_bindings, &b);
    return b.id;
}

bool UIApplication::commandEnabled(UICommandId id)
{
    const Binding *b = findBinding(id);
    if (!b) {
        return false;
    }
    switch (b->choice) {
    case CHOICE_FONT:      return _style == UI_STYLE_MODERN;
    case CHOICE_FONT_SIZE: return _style == UI_STYLE_MODERN && !_fontFamily.empty();
    default:               return !b->enabled || (this->*b->enabled)();
    }
}

bool UIApplication::commandChecked(UICommandId id)
{
    const Binding *b = findBinding(id);
    if (!b) {
        return false;
    }
    switch (b->choice) {
    case CHOICE_THEME: return _themeId.equals(_themes.id(b->value));
    case CHOICE_STYLE: return b->value == (int)_style;
    case CHOICE_ZOOM:  return b->value == _zoom;
    case CHOICE_FONT:  return _fontFamily.equals(_fontChoices.at(b->value).cStr());
    case CHOICE_FONT_SIZE: return b->value == _fontSize;
    case CHOICE_TOOLBAR: return _toolBarShown;
    default:           return false;
    }
}

void UIApplication::commandExecute(UICommandId id)
{
    const Binding *b = findBinding(id);
    if (!b) {
        return;
    }
    switch (b->choice) {
    case CHOICE_THEME: setTheme(_themes.id(b->value)); break;
    case CHOICE_STYLE: setStyle((UIStyle)b->value); break;
    case CHOICE_ZOOM:  setZoom(b->value); break;
    case CHOICE_FONT:  setFont(_fontChoices.at(b->value).cStr(), _fontSize); break;
    case CHOICE_FONT_SIZE: setFont(_fontFamily.cStr(), b->value); break;
    case CHOICE_TOOLBAR:
        _toolBarShown = !_toolBarShown;
        _root->toolBar()->setVisible(_toolBarShown);
        _root->layout();
        break;
    default:           (this->*b->action)(); break;
    }
}

/* ---- Timers ------------------------------------------------------------ */

AppTimerId UIApplication::addTimer(uint64_t intervalNs, bool repeat, Action action)
{
    TimerBinding *t = new TimerBinding;
    CORE_VERIFY(_loop != NULL && action != NULL);
    t->app = this;
    t->action = action;
    t->repeat = repeat;
    t->id = app_loop_add_timer(_loop, intervalNs, repeat, onTimer, t);
    core_array_append(&_timers, &t);
    return t->id;
}

void UIApplication::removeTimer(size_t index)
{
    TimerBinding *t = *CORE_ARRAY_AT(&_timers, TimerBinding *, index);
    if (_loop) {
        app_loop_cancel_timer(_loop, t->id);
    }
    core_array_remove_swap(&_timers, index);
    delete t;
}

void UIApplication::cancelTimer(AppTimerId id)
{
    size_t i;
    for (i = 0; i < _timers.count; i++) {
        if ((*CORE_ARRAY_AT(&_timers, TimerBinding *, i))->id == id) {
            removeTimer(i);
            return;
        }
    }
}

void UIApplication::onTimer(void *user)
{
    TimerBinding *t = static_cast<TimerBinding *>(user);
    UIApplication *app = t->app;
    Action action = t->action;

    if (!t->repeat) {
        app->cancelTimer(t->id);   /* frees `t`: it has fired for good */
    }
    (app->*action)();
}

/* ---- Themes ------------------------------------------------------------ */

bool UIApplication::setTheme(const char *id)
{
    int i = _themes.find(id);
    if (i < 0) {
        return false;
    }
    _themeId.set(_themes.id(i));
    _themeChosen = true;
    if (_screen) {
        size_t k;
        _screen->setTheme(_themes.theme(i));
        for (k = 0; k < _extras.count; k++) {
            (*CORE_ARRAY_AT(&_extras, ExtraWindow *, k))->screen->setTheme(_themes.theme(i));
        }
    }
    return true;
}

void UIApplication::setStyle(UIStyle style)
{
    _styleChosen = true;
    if (style != _style) {
        _style = style;
        if (_screen) {
            switchStyle();
        }
    }
}

void UIApplication::setZoom(int zoom)
{
    int scale;
    _zoom = CORE_CLAMP(zoom, (int)ZOOM_AUTO, (int)MAX_ZOOM);
    scale = _zoom != ZOOM_AUTO ? _zoom : _displayOpen ? plat_display_scale() : 1;
    if (scale != _scale) {
        _scale = scale;
        if (_screen) {
            remakeFont();   /* the font, the surfaces and the look at the new scale */
        }
    }
}

void UIApplication::setFont(const char *family, int size)
{
    size = CORE_CLAMP(size, (int)UIPixelFont::MIN_SIZE, (int)UIPixelFont::MAX_SIZE);
    if (strcmp(family, _fontFamily.cStr()) == 0 && size == _fontSize) {
        return;
    }
    _fontFamily.set(family);
    _fontFile.set("");
    _fontSize = size;
    if (_screen) {
        UIFontFace *old = _fontFace;
        _fontFace = loadFontFace();
        remakeFont();
        delete old;   /* after the font that drew with it */
    }
}

const char *const UIApplication::BUILTIN_FONT = "System";

UIAppearance UIApplication::appearance() const
{
    UIAppearance a;
    a.style = _style;
    a.theme = _themeId;
    a.zoom = _zoom;
    a.font = _fontFamily;
    a.fontSize = _fontSize;
    return a;
}

void UIApplication::setAppearance(const UIAppearance &a)
{
    setTheme(a.theme.cStr());
    setStyle(a.style);
    setZoom(a.zoom);
    setFont(a.font.cStr(), a.fontSize);
}

const UIStringList &UIApplication::fontFamilies()
{
    _fontCatalog.scan();
    return _fontCatalog.families();
}

/* From the file it was found in last time, if it still holds that family; else looked for. */
UIFontFace *UIApplication::loadFontFace()
{
    CoreError   err;
    UIFontFace *face = NULL;
    if (_fontFamily.empty()) {
        return NULL;
    }
    if (!_fontFile.empty()) {
        face = UIFontFace::load(_fontFile.cStr(), _fontIndex, NULL);
        if (face && strcmp(face->family(), _fontFamily.cStr()) == 0) {
            return face;
        }
        delete face;
        _fontFile.set("");
    }
    if (_fontCatalog.families().find(_fontFamily.cStr()) < 0) {
        _fontCatalog.scan();
    }
    face = _fontCatalog.open(_fontFamily.cStr(), &err);
    if (!face) {
        core_log_warn("ui", "%s: the built-in font is used", err.message);
    }
    return face;
}

void UIApplication::remakeFont()
{
    UIPixelFont *old = _pixelFont;
    _pixelFont = _fontFace ? new UIPixelFont(_font, _fontFace, _fontSize, _scale)
                           : new UIPixelFont(_font, _scale);
    switchStyle();   /* the old surfaces, which drew with the old font, go */
    delete old;
}

/* The panels stay as they are, their sizes converted (one layout serves
 * both styles). */
void UIApplication::switchStyle()
{
    UISurface *oldSurface = _surface;
    UILook *oldLook = _look;
    int width, height;

    if (_window) {
        PlatFramebuffer fb = plat_window_framebuffer(_window);
        width = fb.width;
        height = fb.height;
    } else {
        width = oldSurface->sizeUnits().w * oldSurface->unitWidth();
        height = oldSurface->sizeUnits().h * oldSurface->unitHeight();
    }
    createStyle(_style, &_surface, &_look);
    _surface->resize(width, height);
    _screen->setStyle(_surface, _look);
    switchExtras();
    delete oldLook;
    delete oldSurface;
}

/* The panels' windows (also closing ones: their screens still refer to the
 * look) take the new style at their size. */
void UIApplication::switchExtras()
{
    size_t i;
    for (i = 0; i < _extras.count; i++) {
        ExtraWindow *x = *CORE_ARRAY_AT(&_extras, ExtraWindow *, i);
        UISurface *old = x->surface;
        UISize units = old->sizeUnits();
        int width = units.w * old->unitWidth(), height = units.h * old->unitHeight();
        if (x->window) {
            PlatFramebuffer fb = plat_window_framebuffer(x->window);
            width = fb.width;
            height = fb.height;
        }
        x->surface = createSurface(_style);
        x->surface->resize(width, height);
        x->screen->setStyle(x->surface, _look);
        delete old;
    }
}

/* A command that chooses a theme or a style, once ("&Name": the first
 * letter is the hotkey; '&' in names is literal). */
void UIApplication::addChoiceCommand(const char *id, const char *name, Choice choice, int value)
{
    CoreStrBuf text;
    Binding b;
    if (findBinding(id)) {
        return;
    }
    core_strbuf_init(&text);
    core_strbuf_append_cstr(&text, "&");
    UIHotkeyLabel::appendEscaped(name, &text);
    b.id = _commands.add(id, core_strbuf_cstr(&text), UIShortcut(), this);
    b.action = NULL;
    b.enabled = NULL;
    b.choice = choice;
    b.value = value;
    core_array_append(&_bindings, &b);
    core_strbuf_fini(&text);
}

UIMenu *UIApplication::createThemeMenu(const char *label)
{
    UIMenu *menu = new UIMenu(label);
    int i;

    for (i = 0; i < _themes.count(); i++) {
        CoreStrBuf id;
        core_strbuf_init(&id);
        core_strbuf_append_fmt(&id, "theme.%s", _themes.id(i));
        addChoiceCommand(core_strbuf_cstr(&id), _themes.name(i), CHOICE_THEME, i);
        menu->addCommand(findBinding(core_strbuf_cstr(&id))->id);
        core_strbuf_fini(&id);
    }
    return menu;
}

void UIApplication::setToolBar(UIWidget *bar)
{
    addChoiceCommand("ui.toolBar", "Toolbar", CHOICE_TOOLBAR, 0);
    bar->setVisible(_toolBarShown);
    _root->setToolBar(bar);
}

UIMenu *UIApplication::createStyleMenu(const char *label)
{
    UIMenu *menu = new UIMenu(label);
    addChoiceCommand("style.retro", "Retro", CHOICE_STYLE, UI_STYLE_RETRO);
    addChoiceCommand("style.modern", "Modern", CHOICE_STYLE, UI_STYLE_MODERN);
    menu->addCommand(findBinding("style.retro")->id);
    menu->addCommand(findBinding("style.modern")->id);
    return menu;
}

static const struct {
    const char *id, *name;
} ZOOMS[UIApplication::MAX_ZOOM + 1] = {
    { "zoom.auto", "Auto" }, { "zoom.100", "100%" }, { "zoom.200", "200%" },
    { "zoom.300", "300%" }, { "zoom.400", "400%" },
};

const char *UIApplication::zoomName(int zoom)
{
    return ZOOMS[CORE_CLAMP(zoom, (int)ZOOM_AUTO, (int)MAX_ZOOM)].name;
}

UIMenu *UIApplication::createZoomMenu(const char *label)
{
    UIMenu *menu = new UIMenu(label);
    for (int i = 0; i <= MAX_ZOOM; i++) {
        addChoiceCommand(ZOOMS[i].id, ZOOMS[i].name, CHOICE_ZOOM, i);
        menu->addCommand(findBinding(ZOOMS[i].id)->id);
    }
    return menu;
}

UIMenu *UIApplication::createFontMenu(const char *label)
{
    UIMenu             *menu = new UIMenu(label);
    const UIStringList &families = fontFamilies();
    int                 i;
    if (_fontChoices.count() == 0) {
        _fontChoices.add("");
    }
    addFontChoice(menu, 0);
    if (families.count() > 0 || !_fontFamily.empty()) {
        menu->addSeparator();
    }
    for (i = 0; i < families.count(); i++) {
        addFontChoice(menu, choiceOf(families.at(i).cStr()));
    }
    if (!_fontFamily.empty() && families.find(_fontFamily.cStr()) < 0) {
        addFontChoice(menu, choiceOf(_fontFamily.cStr()));   /* not installed (any more) */
    }
    return menu;
}

/* `family`'s index in _fontChoices, added if new. */
int UIApplication::choiceOf(const char *family)
{
    int i = _fontChoices.find(family);
    return i >= 0 ? i : _fontChoices.add(family);
}

/* The command of the font _fontChoices[choice], into `menu`. */
void UIApplication::addFontChoice(UIMenu *menu, int choice)
{
    const char *family = _fontChoices.at(choice).cStr();
    CoreStrBuf  id;
    core_strbuf_init(&id);
    core_strbuf_append_fmt(&id, "font.%s", choice == 0 ? "system" : family);
    addChoiceCommand(core_strbuf_cstr(&id), choice == 0 ? BUILTIN_FONT : family, CHOICE_FONT,
                     choice);
    menu->addCommand(findBinding(core_strbuf_cstr(&id))->id);
    core_strbuf_fini(&id);
}

UIMenu *UIApplication::createFontSizeMenu(const char *label)
{
    UIMenu *menu = new UIMenu(label);
    char    id[16], name[8];
    int     size;
    for (size = UIPixelFont::MIN_SIZE; size <= UIPixelFont::MAX_SIZE; size++) {
        snprintf(id, sizeof id, "fontSize.%d", size);
        snprintf(name, sizeof name, "%d", size);
        addChoiceCommand(id, name, CHOICE_FONT_SIZE, size);
        menu->addCommand(findBinding(id)->id);
    }
    return menu;
}

/* ---- Conveniences ------------------------------------------------------ */

UICommandId UIApplication::messageBox(const char *title, const char *text, unsigned buttons)
{
    return UIMessageBox::show(dock(), title, text, buttons);
}

bool UIApplication::pixels(UIPixels *out) const
{
    PlatFramebuffer fb;
    if (!_window) {
        return false;
    }
    fb = plat_window_framebuffer(_window);
    core_free(_shown);
    _shown = (uint32_t *)core_alloc((size_t)fb.width * (size_t)fb.height * sizeof *_shown);
    plat_window_read(_window, _shown, fb.width);
    out->data = _shown;
    out->width = fb.width;
    out->height = fb.height;
    out->stride = fb.width;
    return true;
}
