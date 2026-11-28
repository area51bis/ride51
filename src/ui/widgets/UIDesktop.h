/*
 * ui/widgets/UIDesktop.h - The area that holds the windows (03 §6).
 *
 * Paints the desktop background through the look. Windows are its children;
 * the last child is on top. When the desktop shrinks, windows are moved so
 * their title bar stays reachable, and zoomed windows are refitted.
 *
 * Window management for the application's commands (11 §4: the commands
 * are the application's, the behaviour is here): cycling through the
 * windows, cascade and tile. Cascade and tile arrange the visible
 * resizable windows (dialogs and fixed-size tool windows keep their
 * place) and restore zoomed ones first.
 */
#ifndef UI_WIDGETS_DESKTOP_H
#define UI_WIDGETS_DESKTOP_H

#include "ui/UIWidget.h"

class UIWindow;

class UIDesktop : public UIWidget {
public:
    UIDesktop();

    virtual void paint(UIPaintContext &ctx);
    virtual void layout();

    /* Adds a window on top, makes it active and keeps it on the desktop. */
    void addWindow(UIWindow *window);

    /* Topmost visible window, or NULL. */
    UIWindow *topWindow() const;
    int       windowCount() const;   /* visible windows */

    /* Next: the bottom window comes to the top and takes the focus, so
     * repeating it visits every window. Previous: the top window goes to
     * the bottom and the new top one takes the focus. */
    void selectNext();
    void selectPrevious();
    /* Windows overlap from the top-left corner, one character and one line
     * apart, the top one last (in front). */
    void cascade();
    /* Windows share the desktop in a grid, as square as possible: the top
     * window at the top-left, columns filled top to bottom. */
    void tile();

private:
    /* The windows that cascade and tile arrange, bottom to top; returns
     * their count (the caller frees *out with delete[]). */
    int arrangeable(UIWindow ***out) const;
};

#endif /* UI_WIDGETS_DESKTOP_H */
