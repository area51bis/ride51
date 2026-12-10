/*
 * ui/UIClipboard.h - Clipboard used by text widgets (03 §8).
 *
 * Widgets reach the clipboard through their screen, never through the
 * platform directly, so the same code runs in headless tests. Every screen
 * starts with an in-process clipboard; the application replaces it with the
 * system one (UIPlatClipboard) once it has a window.
 *
 * Ownership: implementations own the text they hold. A UIPlatClipboard does
 * not own its window. Thread-safety: UI thread only.
 */
#ifndef UI_CLIPBOARD_H
#define UI_CLIPBOARD_H

#include "core/str.h"
#include "plat/display.h"
#include "ui/UIString.h"

class UIClipboard {
public:
    virtual ~UIClipboard();

    virtual void setText(const char *utf8, size_t len) = 0;
    /* Appends the clipboard text to `out`. Returns false if it holds no text. */
    virtual bool getText(CoreStrBuf *out) = 0;

    /* A whole line copied (Copy or Cut without a selection, IntelliJ's): set as text, and
     * known as a line, so a paste of it goes in above the cursor's line. */
    void setLine(const char *utf8, size_t len);
    /* Whether `utf8` is the last line set (the clipboard's text, as getText gave it). */
    bool isLine(const char *utf8, size_t len) const;

private:
    UIString _line;
};

/* Keeps the text inside the process (tests, and screens without a window). */
class UIMemoryClipboard : public UIClipboard {
public:
    virtual void setText(const char *utf8, size_t len);
    virtual bool getText(CoreStrBuf *out);

private:
    UIString _text;
};

/* The system clipboard of a platform window. */
class UIPlatClipboard : public UIClipboard {
public:
    explicit UIPlatClipboard(PlatWindow *window) : _window(window) {}

    virtual void setText(const char *utf8, size_t len);
    virtual bool getText(CoreStrBuf *out);

private:
    PlatWindow *_window;
};

#endif /* UI_CLIPBOARD_H */
