/*
 * ui/widgets/UIFindBar.h - Find and replace in a code editor (04 §2), as
 * IntelliJ does it: a bar above the editor, not a dialog, so the text
 * stays in sight and editable.
 *
 *     Find:    [pattern          ] [ ] Match case [ ] Words [ ] Regex  3 of 12
 *                                                       Previous Next  ×
 *     Replace: [replacement      ]  Replace  Replace all
 *
 * Typing in the find field searches as it goes, from where the cursor was
 * when the bar opened, selecting the match and marking every other one in
 * the editor. Enter (or F3) finds the next match, Shift+Enter the previous
 * one (both wrap around); Esc closes the bar and gives the focus back to
 * the editor. In the replace field Enter replaces the match and finds the
 * next one. Replace all is one undo step. A bad regular expression shows
 * its error where the count goes.
 *
 * Ownership: owns its controls; does not own the editor.
 * Thread-safety: UI thread only.
 */
#ifndef UI_WIDGETS_FIND_BAR_H
#define UI_WIDGETS_FIND_BAR_H

#include "ui/text/UITextSearch.h"
#include "ui/widgets/UIBox.h"
#include "ui/widgets/UICheckBox.h"
#include "ui/widgets/UICodeEditor.h"
#include "ui/widgets/UILabel.h"
#include "ui/widgets/UITextInput.h"

class UIFindBar : public UIWidget {
public:
    explicit UIFindBar(UICodeEditor *editor);
    virtual ~UIFindBar();

    /* Shows the bar (with the replace row if `replace`), takes a selection
     * of one line as the pattern, and focuses the find field. */
    void open(bool replace);
    /* Hides it, stops marking matches, focuses the editor. */
    void close();
    bool replacing() const { return _replacing; }

    void setPattern(const char *pattern);
    void setOptions(const UITextSearchOptions &options);
    /* Find the next or previous match; false if there is none. */
    bool findNext();
    bool findPrevious();
    /* Replaces the selected match, if it is one, and finds the next. */
    void replace();
    int  replaceAll();

    UITextSearch &search() { return _search; }
    UITextInput  *findField() const { return _find; }
    UITextInput  *replaceField() const { return _replace; }
    const char   *status() const { return _status->text().text().cStr(); }

    virtual void   paint(UIPaintContext &ctx);
    virtual void   layout();
    virtual UISize preferredSize() const;
    virtual bool   onKey(const UIKeyEvent &e);
    virtual bool   onNotify(const UINotification &n);

private:
    struct Button {
        const char *command;
        void (UIFindBar::*run)();
    };
    enum { BUTTON_COUNT = 5 };
    static const Button BUTTONS[BUTTON_COUNT];

    UICodeEditor *_editor;
    UITextSearch  _search;
    UIBox        *_rows;
    UIWidget     *_replaceRow;
    UITextInput  *_find;
    UITextInput  *_replace;
    UICheckBox   *_case;
    UICheckBox   *_words;
    UICheckBox   *_regex;
    UILabel      *_status;
    UITextPos     _origin;      /* where incremental search starts */
    bool          _replacing;

    /* Compiles the pattern of the field and the options; false if bad. */
    bool update();
    void showMatch(const UITextSelection &match);
    void showCount();
    bool selectionIsMatch(UITextSelection *match);
    void next() { findNext(); }
    void previous() { findPrevious(); }
    void replaceEvery() { replaceAll(); }
};

#endif /* UI_WIDGETS_FIND_BAR_H */
