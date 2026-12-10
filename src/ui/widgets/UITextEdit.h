/*
 * ui/widgets/UITextEdit.h - The editing behaviour shared by UITextInput
 * (one line) and UITextArea (several), on the text model of the editor
 * (D-040): a UITextBuffer with its UITextHistory, edited through a
 * UITextEditor. A subclass maps positions to its view and keeps the
 * cursor visible.
 *
 * Keyboard: Left/Right (Ctrl: by word), Home/End (start and end of the
 * line; Ctrl: of the text), with Shift to select; Left/Right without Shift
 * go to the start or end of a selection; Backspace/Delete (Ctrl: a word);
 * Ctrl+A selects all; Ctrl+C / Ctrl+Insert copy, Ctrl+X / Shift+Delete
 * cut, Ctrl+V / Shift+Insert paste; Ctrl+Z undoes, Ctrl+Y and
 * Ctrl+Shift+Z redo. Typed text replaces the selection.
 * Mouse: click places the cursor, Shift+click and dragging select,
 * double-click selects a word, triple-click the line.
 * Context menu (right button, Shift+F10, Menu key): Undo, Redo, Cut, Copy,
 * Paste and Select all, the standard edit commands, which the field also
 * does when they come from a menu or a toolbar (UIFocusCommands).
 *
 * Text: positions are (line, byte column) (UITextBuffer). Line breaks are
 * '\n' (CR LF and CR become '\n'). A single-line field keeps only the first
 * line of what it is given or pasted. A multi-line one turns a tab into
 * four spaces. Other control characters are dropped. Every change made by
 * the user sends UI_NOTIFY_CHANGED; setText does not (and forgets the undo
 * history).
 *
 * Undo: typing and deleting are undone a word or a burst at a time
 * (UITextHistory); the history has no size limit.
 *
 * Read-only (setReadOnly): the user can move, select and copy, but not
 * change the text; Cut, Paste, Undo and Redo are disabled, and the keys
 * that would edit (typing, Enter) go on to the parents. The program still
 * changes it with setText and appendText (a log, the output of a tool).
 *
 * Limits: no overwrite mode; the cursor does not blink. One selection is
 * shown and edited (the model has several cursors; the code editor uses
 * them). A length limit (maxChars) counts the whole text at each edit, so
 * it is meant for short fields.
 */
#ifndef UI_WIDGETS_TEXT_EDIT_H
#define UI_WIDGETS_TEXT_EDIT_H

#include "ui/UIWidget.h"
#include "ui/text/UITextEditor.h"

class UIMenu;

class UITextEdit : public UIWidget, private UITextBufferListener {
public:
    virtual ~UITextEdit();

    /* Replaces the text and forgets the undo history. The cursor goes to
     * the end of a single-line field and to the start of a multi-line one
     * (shown from the top). */
    void            setText(const char *utf8);
    /* The whole text (lines joined with '\n'), built when asked after a
     * change. */
    const UIString &text() const;
    bool            isEmpty() const;
    /* Appends `utf8` at the end of the text as it is ('\n' breaks lines)
     * without moving the cursor or notifying, and forgets the undo history:
     * for text the program writes, such as a log. */
    void            appendText(const char *utf8, size_t length);

    void setReadOnly(bool readOnly);
    bool readOnly() const { return _readOnly; }

    const UITextBuffer &buffer() const { return _buffer; }
    /* Others that hear the text's changes (not owned; removed before they go). */
    void addTextListener(UITextBufferListener *listener) { _buffer.addListener(listener); }
    void removeTextListener(UITextBufferListener *listener) { _buffer.removeListener(listener); }
    const UITextEditor &editor() const { return _editor; }
    int                 lineCount() const { return _buffer.lineCount(); }

    UITextPos cursor() const { return _editor.cursor(); }
    bool      hasSelection() const;
    UITextPos selectionBegin() const;
    UITextPos selectionEnd() const;
    /* Selects from `anchor` to `cursor` (clamped) and puts the cursor there. */
    void      select(UITextPos anchor, UITextPos cursor);
    void      selectAll();

    void copy();
    void cut();
    void paste();
    /* Replaces the selection with `utf8` as the user would (filtered, one
     * undo step, notified). */
    void replaceSelection(const char *utf8, size_t length);
    /* Replaces [from, to) with `utf8` as it is (the program's text, not filtered nor limited),
     * one undo step; the cursors keep their place in the text (UITextEditor::replaceEach) and
     * the view does not move. Notified as a change. */
    void replaceRange(UITextPos from, UITextPos to, const char *utf8, size_t length);
    void undo();
    void redo();
    bool canUndo() const;
    bool canRedo() const;
    /* Whether the text differs from the last save point (setText and
     * markSaved set it; undoing back to it clears the mark). */
    bool isModified() const { return _history.isModified(); }
    void markSaved() { _history.markSaved(); }

    virtual bool onKey(const UIKeyEvent &e);
    virtual bool onText(uint32_t codepoint, uint32_t modifiers);
    virtual bool onMouse(const UIMouseEvent &e);
    /* The text cursor (I-beam); the scroll bars are children of their own. */
    virtual PlatCursor cursorAt(int x, int y) const;
    virtual void onFocusChanged(bool focused);
    virtual bool focusCommandState(UICommandId id, bool *enabled) const;
    virtual void runFocusCommand(UICommandId id);
    virtual bool onContextMenu(int x, int y, bool keyboard);

protected:
    /* `maxChars` limits the length in characters, line breaks included
     * (0 = no limit). */
    UITextEdit(int maxChars, bool multiline);
    /* The text's commands of the context menu: Undo, Redo, Cut, Copy, Paste, Select all. */
    static void addEditCommands(UIMenu *menu);

    UITextEditor &mutableEditor() { return _editor; }
    /* Tabs typed, pasted or given stay tabs (the code editor); otherwise a
     * multi-line field turns each into four spaces. */
    void          setKeepsTabs(bool keeps) { _keepsTabs = keeps; }

    /* Moves the cursor; with `extend` the selection grows to it. */
    void moveTo(UITextPos pos, bool extend);
    /* Replaces the selection with `utf8`, filtered as the field accepts
     * text (see above) and cut to the length limit. */
    void insertText(const char *utf8, size_t length, UITextHistory::Kind kind);
    /* After the editor moved or edited: brings the cursor into view,
     * repaints, and tells of a change. */
    void updated();

    /* The text position for a local point; points beyond the view give the
     * position one step past its edge, so dragging there scrolls. */
    virtual UITextPos positionAt(int x, int y) const = 0;
    /* Scrolls so the cursor is visible (and keeps scroll bars in step). */
    virtual void      scrollToCursor() = 0;
    /* Told of every change of the text, before it is repainted. */
    virtual void      onTextChanged(const UITextChange &change);

private:
    UITextBuffer     _buffer;
    UITextHistory    _history;
    UITextEditor     _editor;
    mutable UIString _utf8;        /* the whole text, while not stale */
    mutable bool     _stale;
    bool             _changed;     /* changed since the last updated() */
    int              _maxChars;
    bool             _multiline;
    bool             _keepsTabs;
    bool             _dragging;
    bool             _readOnly;

    bool hasText() const { return !isEmpty(); }
    /* Copy and Cut: a selection; in several lines, without one, the cursor's line (IntelliJ's) */
    bool canCopy() const { return hasSelection() || _multiline; }
    bool canCut() const { return !_readOnly && canCopy(); }
    bool canPaste() const { return !_readOnly; }
    bool copiesLine() const;
    void pasteLine(const char *text, size_t length);
    int  charCount() const;
    void filter(CoreStrBuf *out, const char *utf8, size_t len) const;
    /* The standard edit commands: what each does, and when it can. */
    struct EditCommand;
    static const EditCommand EDIT_COMMANDS[];
    /* The edit command `id` (index into EDIT_COMMANDS), or -1. */
    static int editCommand(UICommandId id);
    void deleteTo(UITextEditor::Move how);
    virtual void textChanged(const UITextChange &change);
};

#endif /* UI_WIDGETS_TEXT_EDIT_H */
