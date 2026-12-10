/*
 * ide/debug/IDEScreenPanel.h - The emulator's screen in the IDE (D-051's
 * integrated mode, 08 §3): the program's picture as its emulator draws
 * it, with the keyboard and the mouse.
 *
 * The picture comes from the memory the session shares with the emulator
 * (IDEDebugSession::currentFrame, rdp_screen.h), shown with the shape a
 * monitor gave it (UIPictureView), the host's pointer hidden where the
 * machine shows its own. While the panel has the focus every key goes to
 * the emulator by its position (presses, releases, a held key's repeat)
 * and so do the mouse's movement and buttons (IDEDebugSession::input,
 * the protocol's INPUT), also while the program runs; Ctrl+Alt+G (the
 * capture, IDEDebugger's run.captureInput) and Right Ctrl (its release)
 * stay the IDE's. The last picture stays after the program ends.
 *
 * It is a panel apart (UIDockPanel::setApart: a group of its own at the
 * right of the documents, so stopping in the debugger shows CPU and the
 * others without hiding it), and when a program starts and whenever its
 * picture changes size it is made large enough to show it at its own
 * width (UIDockArea::fitPanel; the documents and the panels beside it give
 * the room).
 *
 * Above the picture, a row of the emulator's basic controls (as an
 * emulator's own window has them), icons, each combo after its own (its
 * name in the tooltips): the platform's machine settings that matter most (MS-DOS: Processor and
 * Clock, dos.cpu and dos.mhz; the Spectrum: Model and ROMs, zx.machine and
 * zx.roms), and Settings (run.editConfigurations: every Run setting, the
 * screen in this panel or a window among them). A setting chosen there
 * is written where the settings dialogs keep it (IDEWorkspace::setSetting)
 * and, while a program runs, it runs again with it. The row is that of the
 * program shown (its target's, when it started), while it runs and after
 * it ends, until another starts: another target chosen meanwhile leaves the
 * row as it was, disabled (its settings would go to the other target);
 * choosing that target again enables it (another project opened: not
 * until a program runs). Before any program, it follows the active target.
 *
 * Ownership: owns its view and controls; not the session or the
 * workspace. Thread-safety: UI thread only.
 */
#ifndef IDE_DEBUG_SCREEN_PANEL_H
#define IDE_DEBUG_SCREEN_PANEL_H

#include "ide/debug/IDEDebugSession.h"
#include "ide/workspace/IDEWorkspace.h"
#include "ui/dock/UIDockPanel.h"
#include "ui/widgets/UIBox.h"
#include "ui/widgets/UIComboBox.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UIPictureView.h"

class IDEScreenPanel : public UIDockPanel, private UIPictureListener,
                       private IDEWorkspaceListener {
public:
    enum { MAX_CHOICES = 4 };

    /* Told when a setting chosen in the row needs the program shown started again. */
    class Listener {
    public:
        virtual ~Listener() {}
        virtual void screenSettingChanged() = 0;
    };

    IDEScreenPanel();
    virtual ~IDEScreenPanel();

    void setListener(Listener *listener) { _listener = listener; }

    /* What the machine settings are read from and written to (not owned; NULL: none). */
    void setWorkspace(IDEWorkspace *workspace);
    /* The combo of setting `key` in the row, or NULL when the platform shows none. */
    UIComboBox *choice(const char *key) const;

    virtual bool onNotify(const UINotification &n);

    UIPictureView *view() const { return _view; }
    /* Shows the session's picture (a new one came, or it started), and sends it the keys. */
    void update(IDEDebugSession &session);
    /* A program of the active target starts: the panel is fitted to its first picture, the row
     * is that target's from now on. */
    void started();

private:
    struct Choice {
        const IDESettingInfo *info;
        UIBox                *pair;   /* the icon and the combo, side by side */
        UILabel              *icon;   /* its icon, its name in the tooltip */
        UIComboBox           *combo;
        UIStringList          values;   /* by the combo's items */
    };

    UIPictureView   *_view;
    Listener        *_listener;
    IDEDebugSession *_session;
    UISize           _fitted;   /* the picture's size it was last fitted to */
    IDEWorkspace    *_workspace;
    UIString         _platform;   /* whose settings the row shows */
    bool             _shown;      /* a program's picture is shown */
    int              _shownTarget;   /* the target it was started from (-1: no project; -2:
                                      * another project's) */
    UIString         _shownPlatform;
    Choice           _choices[MAX_CHOICES];

    /* The row for the workspace's platform, its values as they are now; kept and disabled while
     * the program shown is another target's. */
    void showChoices();
    /* Whether the active target is the one of the program shown (or none is shown). */
    bool followsTarget() const;
    virtual void workspaceChanged(IDEWorkspace &workspace, unsigned what);

    void send(const RdpInput &input);
    virtual void pictureKey(PlatScancode scancode, bool down);
    virtual void pictureKeyRepeat(PlatScancode scancode);
    virtual void pictureMotion(int dx, int dy, int width, int height);
    virtual void pictureButtons(unsigned buttons);

    IDEScreenPanel(const IDEScreenPanel &);
    IDEScreenPanel &operator=(const IDEScreenPanel &);
};

#endif /* IDE_DEBUG_SCREEN_PANEL_H */
