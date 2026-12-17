/*
 * ui/UIApplication.h - Base class of an application built with the ui
 * library (D-025).
 *
 * An application derives from UIApplication, builds its user interface in
 * onStart() (commands, menus, status bar, windows) and calls run() from
 * main(). UIApplication owns and hides everything below the widgets: the
 * display and its main window, the HiDPI scale, the surface and the look,
 * the screen, the app loop (events, timers, modal runs), the system
 * clipboard, the command table and the themes. Nothing in the application
 * needs to include a plat header.
 *
 *   class Editor : public UIApplication {
 *   public:
 *       Editor() : UIApplication("editor", "My editor") {}
 *   protected:
 *       virtual bool onStart(int argc, char **argv)
 *       {
 *           addCommand("file.new", "&New", UIShortcut('n', PLAT_MOD_CTRL),
 *                      UI_ACTION(Editor, newFile));
 *           ...
 *           return true;
 *       }
 *   private:
 *       void newFile() { ... }
 *   };
 *   int main(int argc, char **argv) { Editor app; return app.run(argc, argv); }
 *
 * Commands are bound to member functions of the application (UI_ACTION),
 * optionally with a member function that says whether they are enabled
 * (UI_CONDITION); timers likewise. Themes: the built-in ones plus the JSON
 * files of config/themes, every program's (UIThemeRegistry); setTheme()
 * switches at runtime and createThemeMenu() offers them in a menu. The
 * style (retro or modern, D-034) is chosen apart, with setStyle() or the
 * menu of createStyleMenu(); every theme serves both styles. Switching the
 * style replaces the surface and the look, converts the geometry of every
 * widget; the panels stay where they are.
 *
 * Settings: "<config dir>/<name>/settings.json" keeps the style, the
 * theme, the zoom, the modern style's font, the folder the file choosers
 * start in, whether the toolbar shows (setToolBar) and the main window's
 * size and whether it is maximized (member "ui"; the size in pixels at
 * scale 1, so it means the same on another screen), loaded
 * when starting (a style or theme chosen before starting wins) and saved
 * when stopping; the application adds its own members (readSettings,
 * writeSettings).
 *
 * Panels (UIDockArea, 03 §6): the application adds its panels to dock()
 * in onStart(); the dock commands (ui.dock.*, ui.panel.<id>) are in the
 * command table. The application hosts the panels in window mode
 * (UIDockWindowHost): each gets a window of the system with a screen of
 * its own (headless: a screen without a window) that shares the look,
 * theme, style, commands, clipboard and loop; events, painting and the
 * cursor go to every window, and the dock and standard commands follow
 * the window that last had the system focus or input. Closing such a
 * window hides its panel. When there are panels, their layout is loaded
 * after onStart() from "<config dir>/<name>/layout.json" and saved on
 * stop; one layout serves both styles (switching converts its sizes). A
 * layout that cannot be used gives the default one, and the user is told
 * once the application runs.
 *
 * Headless mode (tests, tools): startHeadless() builds everything except
 * the display and the window; the caller injects events through screen()
 * and calls stop().
 *
 * Ownership: the application owns everything it creates; widgets added to
 * root() or desktop() belong to the widget tree, which it deletes on stop.
 * Thread-safety: UI thread only (post work from other threads with
 * app_loop_post on loop()).
 */
#ifndef UI_APPLICATION_H
#define UI_APPLICATION_H

#include "app/loop.h"
#include "core/array.h"
#include "ui/UICommandTable.h"
#include "ui/UIMenu.h"
#include "ui/UIScreen.h"
#include "ui/UIString.h"
#include "ui/UIFontCatalog.h"
#include "ui/UIThemeRegistry.h"
#include "ui/dock/UIDockWindowHost.h"
#include "ui/widgets/UIAppRoot.h"

class UIFont;
class UIPixelFont;
class UIPlatClipboard;

/* How everything looks, as Settings ▸ Appearance chooses it
 * (UIApplication::appearance, setAppearance). */
struct UIAppearance {
    UIStyle  style;
    UIString theme;      /* a theme's id */
    int      zoom;       /* UIApplication::ZOOM_AUTO, or 1 to MAX_ZOOM */
    UIString font;       /* a system font's family, "" = the built-in font ("System") */
    int      fontSize;   /* units per em */
};

/* The application's pixels (screenshots). */
struct UIPixels {
    const uint32_t *data;     /* 0x00RRGGBB */
    int             width;
    int             height;
    int             stride;   /* in pixels */
};

class UIApplication : public UICommandHandler, public UIDockWindowHost {
public:
    typedef void (UIApplication::*Action)();
    typedef bool (UIApplication::*Condition)();

    /* `name` is the program's name ("ride51", "ride-zx"), which names its
     * configuration directory, config/<name>/ (D-029); `title` is the main
     * window's title. */
    UIApplication(const char *name, const char *title);
    virtual ~UIApplication();

    /* Initial size of the main window, in characters of the UI font
     * (default 80 x 25), whatever the style, when the settings keep none;
     * maximized: it opens so (its size the restored one), as an IDE does. */
    void setInitialSize(int columns, int rows, bool maximized = false);
    void setTitle(const char *title);
    /* Before start: the windows' icon, data/icons/apps/<name>.ico (D-078; a program's own
     * file: without it the program does not start). None by default. */
    void setIcon(const char *name);
    /* Before start: the main window drawn by the GPU where the system can (an emulator's,
     * D-135: UIScreen::gpu, its pictures scaled there). Off by default. */
    void setGpu(bool gpu) { _gpu = gpu; }
    /* Before stop: the settings file is only read, never written (a program that only tells
     * something with another one's settings). */
    void keepSettingsFile() { _settingsLocked = true; }
    const char *name() const { return _name.cStr(); }

    /* Opens the display and the main window, calls onStart, runs until
     * quit(), calls onStop and closes everything. Returns the exit code. */
    int run(int argc, char **argv);
    /* Like run's start, without display or window. Returns onStart's
     * result; call stop() when done (also when it failed). */
    bool startHeadless(int argc, char **argv);
    void stop();
    /* Ends run() once the current event is handled. */
    void quit(int exitCode = 0);
    bool started() const { return _screen != NULL; }

    UIScreen       *screen() const { return _screen; }
    UIAppRoot      *root() const { return _root; }
    UIDesktop      *desktop() const { return _root ? _root->desktop() : NULL; }
    UIDocumentTabs *documentTabs() const { return _root ? _root->documentTabs() : NULL; }
    UIDockArea     *dock() const { return _root ? _root->dock() : NULL; }
    UICommandTable &commands() { return _commands; }
    AppLoop        *loop() const { return _loop; }

    /* ---- Commands, bound to member functions --------------------------- */

    UICommandId addCommand(UICommandId id, const char *label, UIShortcut shortcut,
                           Action action, Condition enabled = NULL);
    virtual bool commandEnabled(UICommandId id);
    virtual bool commandChecked(UICommandId id);
    virtual void commandExecute(UICommandId id);

    /* ---- Timers -------------------------------------------------------- */

    AppTimerId addTimer(uint64_t intervalNs, bool repeat, Action action);
    void       cancelTimer(AppTimerId id);

    /* ---- Themes -------------------------------------------------------- */

    UIThemeRegistry &themes() { return _themes; }
    /* Switches to the theme with this id; false if there is none. */
    bool        setTheme(const char *id);
    const char *themeId() const { return _themeId.cStr(); }
    /* A menu with one command per theme ("theme.<id>"), owned by the caller
     * (usually added to a menu bar). */
    UIMenu     *createThemeMenu(const char *label);

    /* ---- Styles -------------------------------------------------------- */

    /* Before start: the style to start with (default retro); running: the
     * style switches at once. */
    void    setStyle(UIStyle style);
    UIStyle style() const { return _style; }
    /* A menu with "style.retro" and "style.modern", owned by the caller. */
    UIMenu *createStyleMenu(const char *label);

    /* ---- The toolbar ---------------------------------------------------- */

    /* The main screen's toolbar (owned by the root), and the command "ui.toolBar" (Toolbar,
     * checked while it shows: IntelliJ's View ▸ Appearance ▸ Toolbar) that shows or hides it,
     * kept in settings.json; shown by default. */
    void setToolBar(UIWidget *bar);

    /* ---- Zoom ---------------------------------------------------------- */

    /* How large everything is drawn: the font's pixels (and every unit) times `zoom` (1 to
     * MAX_ZOOM), or ZOOM_AUTO, the desktop's (its DPI, D-010). Kept in settings.json; running,
     * applied at once (the window keeps its size, holding fewer cells). */
    enum { ZOOM_AUTO = 0, MAX_ZOOM = 4 };
    void    setZoom(int zoom);
    int     zoom() const { return _zoom; }
    /* The scale in use: the zoom, or the desktop's with ZOOM_AUTO. */
    int     scale() const { return _scale; }
    /* A menu with "zoom.auto", "zoom.100" to "zoom.400" (checked: the zoom), owned by the
     * caller: the emulators' View ▸ Zoom (the IDE's is in its Settings). */
    UIMenu *createZoomMenu(const char *label);
    /* A zoom's name: "Auto", "100%"... */
    static const char *zoomName(int zoom);

    /* ---- The modern style's font (D-077) -------------------------------- */

    /* What the built-in 8x16 font is called where a font is chosen (Settings ▸ Appearance,
     * View ▸ Font). */
    static const char *const BUILTIN_FONT;

    /* A monospaced font of the system by its family's name, at `size` units per em
     * (UIPixelFont::MIN_SIZE to MAX_SIZE), or "" for the built-in 8x16 font; the retro
     * style always draws the built-in one. Kept in settings.json; running, applied at
     * once. A family not installed (any more) draws the built-in font, and stays chosen.
     * The zoom applies to either: a system font is rasterized at size x scale pixels. */
    void        setFont(const char *family, int size);
    const char *fontFamily() const { return _fontFamily.cStr(); }
    int         fontSize() const { return _fontSize; }
    /* The monospaced families installed, looked for again at each call, by name. */
    const UIStringList &fontFamilies();

    /* A menu with "font.system" (BUILTIN_FONT) and "font.<family>" for each family
     * installed (and the one chosen, also when it is not any more), checked: the font; and
     * one with "fontSize.<n>", MIN_SIZE to MAX_SIZE, for a system font's size. Owned by the
     * caller: the emulators' View ▸ Font and Font Size (the IDE's are in its Settings). Their
     * commands are enabled in the modern style; sizes, with a system font. */
    UIMenu *createFontMenu(const char *label);
    UIMenu *createFontSizeMenu(const char *label);

    /* All of the above at once (Settings ▸ Appearance). */
    UIAppearance appearance() const;
    void         setAppearance(const UIAppearance &a);

    /* ---- Conveniences -------------------------------------------------- */

    /* UIMessageBox::show over the dock area. */
    UICommandId messageBox(const char *title, const char *text, unsigned buttons);
    /* ---- Panels in windows of the system (UIDockWindowHost) ------------ */

    virtual bool      openWindow(UIDockGroup *group, const char *title, UISize size);
    virtual void      closeWindow(UIDockGroup *group);
    virtual UISize    windowSize(const UIDockGroup *group);
    virtual UIScreen *activeScreen() { return _activeScreen; }
    virtual void      activateScreen(UIScreen *screen);
    /* Panels' windows open now (closed ones not counted). */
    int               windowCount() const;
    /* The pixels of the window of `group` last presented (false headless). */
    bool              windowPixels(const UIDockGroup *group, UIPixels *out) const;

    /* ---- Captured input (an emulator's screen, D-051) ------------------ */

    /* `w` gets every key and the whole mouse, also what the desktop keeps
     * (UIScreen::setInputGrab, plat_window_capture on its window, main or
     * a panel's); the pointer stays over it, hidden. False if the system
     * refused. Headless it is only the screen's. */
    bool      captureInput(UIWidget *w);
    void      releaseInput();
    /* The widget that has the input captured (NULL: none, or it went). */
    UIWidget *inputCaptor() const { return captorScreen() ? _captor : NULL; }

    /* The window as it shows, last presented (windowed mode only; drawn by the GPU, what it
     * draws: plat_window_read); valid until the next call. */
    bool        pixels(UIPixels *out) const;
    int         framesPainted() const { return _frames; }

protected:
    /* The main window (NULL headless). */
    PlatWindow *mainWindow() const { return _window; }
    /* Build the user interface. Returning false ends run() with exit code 1. */
    virtual bool onStart(int argc, char **argv) = 0;
    /* The application's own members of its settings file (beside "ui"),
     * read after onStart (`doc` is the whole document, NULL without one)
     * and written when it stops, before onStop. Default: none. */
    virtual void readSettings(const CoreJsonValue *doc);
    virtual void writeSettings(CoreJsonWriter *w);
    /* The settings file's path (config/<name>/settings.json); false if the
     * directory is not known. */
    bool settingsPath(CoreStrBuf *out) const;
    /* Called before the widgets are destroyed. */
    virtual void onStop();
    /* The user asked to close the main window. Default: quit(). */
    virtual void onCloseRequest();
    /* One of its windows got the focus from the desktop, after it was handled (the user comes
     * back from another program: an IDE looks at its files then). Default: nothing. */
    virtual void onFocusIn();

private:
    struct Binding;
    struct TimerBinding;
    struct ExtraWindow;

    UIString         _name;
    UIString         _title;
    int              _columns, _rows;
    bool             _maximized;   /* setInitialSize's */
    bool             _gpu;         /* setGpu's */
    mutable uint32_t *_shown;      /* pixels()' */
    PlatWindow      *_window;
    UIFont          *_font;
    UIPixelFont     *_pixelFont;      /* the modern style's, at _scale */
    UIFontFace      *_fontFace;       /* _fontFamily's, or NULL: the built-in font */
    UIFontCatalog    _fontCatalog;
    UIStringList     _fontChoices;   /* the families of the "font.*" commands; "": built-in */
    UIString         _fontFamily;     /* "" = the built-in font */
    int              _fontSize;
    UIString         _fontFile;       /* where _fontFamily was last found ("": look for it) */
    uint32_t         _fontIndex;      /* its face in that file */
    int              _scale;          /* HiDPI scale of the display */
    int              _zoom;           /* ZOOM_AUTO or 1 to MAX_ZOOM (setZoom) */
    UIStyle          _style;
    UISurface       *_surface;
    UILook          *_look;
    UIScreen        *_screen;
    UIAppRoot       *_root;
    UIPlatClipboard *_clipboard;
    AppLoop         *_loop;
    UICommandTable   _commands;
    UIThemeRegistry  _themes;
    UIString         _themeId;
    CoreArray        _bindings;   /* Binding: commands of this application */
    CoreArray        _timers;     /* TimerBinding* */
    int              _frames;
    int              _exitCode;
    bool             _displayOpen;
    PlatCursor       _cursor;         /* shown on the main window */
    CoreArray        _extras;         /* ExtraWindow*: panels in windows (also closing ones) */
    UIScreen        *_activeScreen;   /* whose window has the system focus */
    UIWidget        *_captor;         /* captured the input, or NULL */
    PlatWindow      *_captureWindow;  /* the window captured for it, or NULL */
    bool             _layoutLocked;   /* the layout file is newer: never saved */
    bool             _settingsLocked; /* the settings file is newer: never saved */
    bool             _styleChosen;    /* setStyle / setTheme were called: the */
    bool             _themeChosen;    /* settings file does not choose them */
    CoreArena        _settingsArena;
    const CoreJsonValue *_settingsDoc;   /* while starting: for readSettings */
    UIString             _iconName;
    struct CorePicture  *_icons;   /* its pictures (core/png), _iconCount of them */
    size_t               _iconCount;
    UIString         _chooserFolder;  /* the screens' (UIScreen::chooserFolder) */
    PlatWindowPlacement _placement;   /* the main window's, at scale 1; width 0: none kept */
    bool             _toolBarShown;   /* Window ▸ Toolbar */
    UIString         _startMessage;   /* told to the user once running */

    bool start(bool headless, int argc, char **argv);
    /* A surface and a look for `style`. */
    UISurface *createSurface(UIStyle style) const;
    void createStyle(UIStyle style, UISurface **surface, UILook **look) const;
    void switchStyle();
    void switchExtras();
    /* _fontFamily's face, loaded (NULL if "" or not installed). */
    UIFontFace *loadFontFace();
    /* The modern font made again (the scale or the font changed), and the style with it. */
    void remakeFont();
    enum Choice { CHOICE_NONE, CHOICE_THEME, CHOICE_STYLE, CHOICE_ZOOM, CHOICE_FONT,
                  CHOICE_FONT_SIZE, CHOICE_TOOLBAR };
    void addChoiceCommand(const char *id, const char *name, Choice choice, int value);
    int  choiceOf(const char *family);
    void addFontChoice(UIMenu *menu, int choice);
    void loadUserThemes();
    enum { MAX_ICONS = 8 };
    bool loadIcon(CoreError *err);
    void applyIcon(PlatWindow *window) const;
    void loadSettings();
    void saveSettings();
    static void writeSettingsFile(CoreJsonWriter *w, void *user);
    bool layoutPath(CoreStrBuf *out) const;
    void loadLayout();
    void saveLayout();
    static void writeLayout(CoreJsonWriter *w, void *user);
    static void showStartMessage(void *user);
    const Binding *findBinding(UICommandId id) const;
    void removeTimer(size_t index);
    ExtraWindow *extraOf(const UIDockGroup *group) const;
    ExtraWindow *extraOf(const PlatWindow *window) const;
    /* The screen of a window becomes the active one (no window to the front). */
    void         activate(UIScreen *screen);
    /* Deletes the windows closed meanwhile (all with `all`). */
    void         flushExtras(bool all);
    void         renderExtras();
    PlatWindow  *windowOf(const UIScreen *screen) const;
    UIScreen    *captorScreen() const;
    /* The captor went (its screen forgot it): the system's capture ends. */
    void         checkCapture();
    static void  showCursor(PlatWindow *window, UIScreen *screen, PlatCursor *shown);


    static void onLoopEvent(const PlatEvent *ev, void *user);
    static void onLoopFrame(void *user);
    static void onTimer(void *user);

    UIApplication(const UIApplication &);
    UIApplication &operator=(const UIApplication &);
};

/* A member function of an application class as an Action or a Condition. */
#define UI_ACTION(Class, method) static_cast<UIApplication::Action>(&Class::method)
#define UI_CONDITION(Class, method) static_cast<UIApplication::Condition>(&Class::method)

#endif /* UI_APPLICATION_H */
