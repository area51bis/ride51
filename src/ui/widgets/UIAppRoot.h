/*
 * ui/widgets/UIAppRoot.h - Root widget of an application screen (03 §6):
 * menu bar at the top, an optional toolbar under it (while it is
 * visible: Window ▸ Toolbar, UIApplication), the dock area in the
 * middle (panels around the desktop of windows, which is its document
 * area), status bar at the bottom, and a popup layer above everything
 * (menus, tooltips).
 *
 * The document area (D-035) holds the documents either as overlapping
 * windows (a UIDesktop, the default) or as tabs (UIDocumentTabs), or is
 * one widget of the application's (an emulator's screen, D-051).
 *
 * Bar heights come from the look, so the same root serves both styles.
 */
#ifndef UI_WIDGETS_APP_ROOT_H
#define UI_WIDGETS_APP_ROOT_H

#include "ui/dock/UIDockArea.h"
#include "ui/dock/UIDocumentTabs.h"
#include "ui/widgets/UIDesktop.h"
#include "ui/widgets/UIMenuBar.h"

enum UIDocumentMode {
    UI_DOCUMENTS_WINDOWS,   /* overlapping windows on a desktop */
    UI_DOCUMENTS_TABS,      /* tabs, as IntelliJ shows its editors */
    UI_DOCUMENTS_WIDGET     /* one widget fills it (setDocumentWidget) */
};

class UIAppRoot : public UIWidget {
public:
    UIAppRoot();

    /* Chooses how the document area holds documents. Only while it holds
     * none (documents are not moved from one mode to the other yet). */
    void           setDocumentMode(UIDocumentMode mode);
    UIDocumentMode documentMode() const { return _mode; }
    /* The document area becomes `widget` (owned): mode UI_DOCUMENTS_WIDGET.
     * Only while no documents are open. */
    void           setDocumentWidget(UIWidget *widget);

    /* Each part is owned; passing NULL removes it. */
    void setMenuBar(UIMenuBar *bar);
    void setStatusBar(UIWidget *bar);
    void setToolBar(UIWidget *bar);

    /* The document area's widget of the mode in use (the other is NULL). */
    UIDesktop      *desktop() const { return _desktop; }
    UIDocumentTabs *documentTabs() const { return _tabs; }
    UIDockArea *dock() const { return _dock; }
    UIMenuBar *menuBar() const { return _menuBar; }
    UIWidget  *statusBar() const { return _statusBar; }
    UIWidget  *toolBar() const { return _toolBar; }

    /* Shows a popup (owned) above everything, at a position in root units. */
    void addPopup(UIWidget *popup);

    virtual void layout();
    /* Alt+letter opens the menu with that hotkey (labels decide the letters,
     * so these cannot be static command shortcuts). */
    virtual bool onKey(const UIKeyEvent &e);

private:
    UIDesktop      *_desktop;
    UIDocumentTabs *_tabs;
    UIDocumentMode  _mode;
    UIDockArea *_dock;
    UIMenuBar *_menuBar;
    UIWidget  *_statusBar;
    UIWidget  *_toolBar;

    void replace(UIWidget **slot, UIWidget *w);
};

#endif /* UI_WIDGETS_APP_ROOT_H */
