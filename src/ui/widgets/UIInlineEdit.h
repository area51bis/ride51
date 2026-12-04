/*
 * ui/widgets/UIInlineEdit.h - A text edited in place, over the widget that
 * shows it (IntelliJ's Set Value in its debugger's tree, Visual Studio's
 * register edited in its Registers window).
 *
 * An input (UITextInput) over a piece of its host's text, its own text
 * where that piece's was, holding a starting text all selected, with the
 * focus. Enter gives what it holds to its listener; Esc and the focus going
 * elsewhere leave the host as it was. Either way the focus goes back to the
 * host. The host ends it (cancel) when what is under it moves: a scroll,
 * its content changing.
 *
 * Ownership: the host owns the input while it is open (a child of it);
 * this object is the host's (a member) and closes it on destruction.
 * Thread-safety: UI thread only.
 */
#ifndef UI_WIDGETS_INLINE_EDIT_H
#define UI_WIDGETS_INLINE_EDIT_H

#include "ui/widgets/UITextInput.h"

class UIInlineEdit {
public:
    /* Who takes the text (Enter). */
    class Listener {
    public:
        virtual ~Listener() {}
        /* What it held; the input is gone already. */
        virtual void inlineEdited(const char *text) = 0;
    };

    UIInlineEdit();
    ~UIInlineEdit();

    /* Opens over `host`: its text from (textX, y), local to the host, one line high, to
     * `right`; holding `text`. False when that is not inside the host. */
    bool open(UIWidget *host, int textX, int y, int right, const char *text,
              Listener *listener);
    bool isOpen() const { return _input != NULL; }
    /* The input while open; NULL otherwise. */
    UITextInput *input() const;
    /* Closes it, leaving the host as it was. */
    void cancel() { close(false); }

private:
    class Input;

    Input    *_input;
    UIWidget *_host;
    Listener *_listener;

    UIInlineEdit(const UIInlineEdit &);
    UIInlineEdit &operator=(const UIInlineEdit &);
    void close(bool commit);
};

#endif /* UI_WIDGETS_INLINE_EDIT_H */
