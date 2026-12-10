#include "ui/widgets/UITextEdit.h"

#include "core/str.h"
#include "ui/UIScreen.h"
#include "ui/widgets/UIPopupMenu.h"

#include <string.h>

enum { TAB_SPACES = 4 };

static bool isControlChar(uint32_t cp)
{
    return cp < 0x20 || cp == 0x7F;
}

UITextEdit::UITextEdit(int maxChars, bool multiline)
    : _editor(_buffer, _history), _stale(false), _changed(false), _maxChars(maxChars),
      _multiline(multiline), _keepsTabs(false), _dragging(false), _readOnly(false)
{
    _buffer.addListener(this);
    _editor.setTabWidth(0);   /* fields hold no tabs: a column per character */
    setFocusable(true);
}

UITextEdit::~UITextEdit()
{
    _buffer.removeListener(this);
}

/* ---- Text -------------------------------------------------------------- */

void UITextEdit::textChanged(const UITextChange &change)
{
    _stale = true;
    _changed = true;
    onTextChanged(change);
}

void UITextEdit::onTextChanged(const UITextChange &change)
{
    CORE_UNUSED(change);
}

const UIString &UITextEdit::text() const
{
    if (_stale) {
        CoreStrBuf all;
        core_strbuf_init(&all);
        _buffer.appendAll(&all);
        _utf8.set(core_strbuf_cstr(&all), all.len);
        core_strbuf_fini(&all);
        _stale = false;
    }
    return _utf8;
}

bool UITextEdit::isEmpty() const
{
    return _buffer.lineCount() == 1 && _buffer.lineLength(0) == 0;
}

/* Characters, line breaks included. */
int UITextEdit::charCount() const
{
    int i, n = lineCount() - 1;
    for (i = 0; i < lineCount(); i++) {
        CoreStr line = _buffer.line(i);
        n += (int)core_utf8_count(line.ptr, line.len);
    }
    return n;
}

/* Bytes up to `room` characters of the run `[p, p + len)`. */
static size_t bytesFor(const char *p, size_t len, int room)
{
    size_t i = 0;
    int    n;
    for (n = 0; n < room && i < len; n++) {
        uint32_t cp;
        i += core_utf8_decode(p + i, len - i, &cp);
    }
    return i;
}

/* Appends to `out` what the field accepts of `utf8` (see the header), up
 * to its length limit with the selection replaced. Runs of printable text
 * are copied as they are (UTF-8 sequences never hold control bytes); only
 * control characters are looked at one by one. */
void UITextEdit::filter(CoreStrBuf *out, const char *utf8, size_t len) const
{
    CoreStrBuf selected;
    int        room = 0x7FFFFFFF, k;
    size_t     i = 0;

    if (_maxChars > 0) {
        core_strbuf_init(&selected);
        _editor.appendSelectedText(&selected);
        room = _maxChars - charCount() + (int)core_utf8_count(selected.data, selected.len);
        core_strbuf_fini(&selected);
    }
    core_strbuf_reserve(out, out->len + len);
    while (i < len && room > 0) {
        size_t end = i;
        char   c;
        while (end < len && !isControlChar((unsigned char)utf8[end])) {
            end++;
        }
        if (end > i) {
            size_t n = end - i;
            if (_maxChars > 0) {
                int count = (int)core_utf8_count(utf8 + i, n);
                n = count > room ? bytesFor(utf8 + i, n, room) : n;
                room -= CORE_MIN(count, room);
            }
            core_strbuf_append(out, utf8 + i, n);
            i = end;
            continue;
        }
        c = utf8[i++];
        if (c == '\r' || c == '\n') {
            if (!_multiline) {
                return;   /* the first line only */
            }
            if (c == '\r' && i < len && utf8[i] == '\n') {
                i++;
            }
            core_strbuf_append_char(out, '\n');
            room--;
        } else if (c == '\t' && _multiline && !_keepsTabs) {
            for (k = 0; k < TAB_SPACES && room > 0; k++, room--) {
                core_strbuf_append_char(out, ' ');
            }
        } else if (c == '\t' && _keepsTabs) {
            core_strbuf_append_char(out, '\t');
            room--;
        }
    }
}

void UITextEdit::setText(const char *utf8)
{
    CoreStrBuf accepted;

    core_strbuf_init(&accepted);
    _editor.setText("", 0, uiTextPos(0, 0));   /* the limit counts from empty */
    filter(&accepted, utf8 ? utf8 : "", utf8 ? strlen(utf8) : 0);
    /* A field is typed into at its end; a longer text is read from the top. */
    _editor.setText(accepted.data ? accepted.data : "", accepted.len,
                    _multiline ? uiTextPos(0, 0) : uiTextPos(0x7FFFFFFF, 0));
    core_strbuf_fini(&accepted);
    _changed = false;
    scrollToCursor();
    invalidate();
}

void UITextEdit::insertText(const char *utf8, size_t length, UITextHistory::Kind kind)
{
    CoreStrBuf accepted;

    if (_readOnly) {
        return;
    }
    core_strbuf_init(&accepted);
    filter(&accepted, utf8, length);
    if (accepted.len > 0 || hasSelection()) {
        _editor.insert(accepted.data, accepted.len, kind);
    }
    core_strbuf_fini(&accepted);
    updated();
}

void UITextEdit::replaceSelection(const char *utf8, size_t length)
{
    insertText(utf8, length, UITextHistory::OTHER);
}

void UITextEdit::replaceRange(UITextPos from, UITextPos to, const char *utf8, size_t length)
{
    UITextSelection range;
    size_t          offsets[2] = { 0, length };
    range.anchor = from;
    range.cursor = to;
    _editor.replaceEach(&range, 1, utf8, offsets);
    invalidate();
    if (_changed) {
        _changed = false;
        notify(UI_NOTIFY_CHANGED);
    }
}

void UITextEdit::deleteTo(UITextEditor::Move how)
{
    if (_readOnly) {
        return;
    }
    _editor.deleteTo(how);
    updated();
}

void UITextEdit::updated()
{
    scrollToCursor();
    invalidate();
    if (_changed) {
        _changed = false;
        notify(UI_NOTIFY_CHANGED);
    }
}

/* ---- Cursor and selection ---------------------------------------------- */

bool UITextEdit::hasSelection() const
{
    return _editor.hasSelectedText();
}

UITextPos UITextEdit::selectionBegin() const
{
    const UITextSelection &s = _editor.primary();
    return s.anchor < s.cursor ? s.anchor : s.cursor;
}

UITextPos UITextEdit::selectionEnd() const
{
    const UITextSelection &s = _editor.primary();
    return s.anchor < s.cursor ? s.cursor : s.anchor;
}

void UITextEdit::select(UITextPos anchor, UITextPos cursor)
{
    _editor.select(anchor, cursor);
    updated();
}

void UITextEdit::selectAll()
{
    _editor.selectAll();
    updated();
}

void UITextEdit::moveTo(UITextPos pos, bool extend)
{
    select(extend ? _editor.primary().anchor : pos, pos);
}

/* ---- Clipboard and history --------------------------------------------- */

/* A copy without a selection, in several lines and one cursor: the cursor's line, its break
 * with it */
bool UITextEdit::copiesLine() const
{
    return _multiline && !hasSelection() && _editor.selectionCount() == 1;
}

void UITextEdit::copy()
{
    UIScreen  *s = screen();
    CoreStrBuf out;
    if (!s || !canCopy()) {
        return;
    }
    core_strbuf_init(&out);
    if (copiesLine()) {
        CoreStr line = _buffer.line(_editor.cursor().line);
        core_strbuf_append(&out, line.ptr, line.len);
        core_strbuf_append_char(&out, '\n');
        s->clipboard()->setLine(out.data, out.len);
    } else {
        _editor.appendSelectedText(&out);
        s->clipboard()->setText(core_strbuf_cstr(&out), out.len);
    }
    core_strbuf_fini(&out);
}

void UITextEdit::cut()
{
    if (!canCut()) {
        return;
    }
    if (hasSelection()) {
        copy();
        deleteTo(UITextEditor::MOVE_CHAR_BACK);   /* the selection */
    } else if (_multiline) {
        copy();
        _editor.deleteLines();                    /* each cursor's line, its break with it */
        updated();
    }
}

void UITextEdit::paste()
{
    UIScreen  *s = screen();
    CoreStrBuf in;

    if (!s) {
        return;
    }
    core_strbuf_init(&in);
    if (s->clipboard()->getText(&in) && !_readOnly) {
        CoreStrBuf accepted;
        core_strbuf_init(&accepted);
        filter(&accepted, in.data, in.len);
        if (copiesLine() && s->clipboard()->isLine(accepted.data, accepted.len)) {
            pasteLine(accepted.data, accepted.len);
        } else {
            _editor.paste(accepted.data, accepted.len);   /* each cursor its line, when it can */
        }
        core_strbuf_fini(&accepted);
        updated();
    }
    core_strbuf_fini(&in);
}

/* A whole line copied (`text`, its break with it) goes in above the cursor's line; the cursor
 * stays where it was in its line */
void UITextEdit::pasteLine(const char *text, size_t length)
{
    UITextPos at = _editor.cursor();
    int lines = 0;
    for (size_t k = 0; k < length; k++) {
        lines += text[k] == '\n';
    }
    _editor.select(uiTextPos(at.line, 0), uiTextPos(at.line, 0));
    _editor.insert(text, length, UITextHistory::OTHER);
    _editor.select(uiTextPos(at.line + lines, at.column), uiTextPos(at.line + lines, at.column));
}

void UITextEdit::undo()
{
    if (_readOnly) {
        return;
    }
    _editor.undo();
    updated();
}

void UITextEdit::redo()
{
    if (_readOnly) {
        return;
    }
    _editor.redo();
    updated();
}

bool UITextEdit::canUndo() const
{
    return !_readOnly && _history.canUndo();
}

bool UITextEdit::canRedo() const
{
    return !_readOnly && _history.canRedo();
}

void UITextEdit::setReadOnly(bool readOnly)
{
    _readOnly = readOnly;
}

void UITextEdit::appendText(const char *utf8, size_t length)
{
    _buffer.insert(_buffer.end(), utf8, length);
    _history.clear(true);
    _changed = false;   /* not the user's change: nobody is told */
    invalidate();
}

/* ---- Events ------------------------------------------------------------ */

void UITextEdit::onFocusChanged(bool focused)
{
    CORE_UNUSED(focused);
    _dragging = false;
    invalidate();
}

/* What Ctrl with a letter does. */
static const struct {
    char key;
    bool shift;   /* with Shift too (otherwise without) */
    void (UITextEdit::*run)();
} CTRL_KEYS[] = {
    { 'a', false, &UITextEdit::selectAll },
    { 'c', false, &UITextEdit::copy },
    { 'x', false, &UITextEdit::cut },
    { 'v', false, &UITextEdit::paste },
    { 'z', false, &UITextEdit::undo },
    { 'z', true, &UITextEdit::redo },
    { 'y', false, &UITextEdit::redo },
};

/* Where the keys of the caret move go, and with Ctrl. */
static const struct {
    PlatScancode     scancode;
    UITextEditor::Move move;
    UITextEditor::Move ctrlMove;
} MOVE_KEYS[] = {
    { PLAT_SCANCODE_LEFT, UITextEditor::MOVE_CHAR_BACK, UITextEditor::MOVE_WORD_BACK },
    { PLAT_SCANCODE_RIGHT, UITextEditor::MOVE_CHAR_FORWARD, UITextEditor::MOVE_WORD_FORWARD },
    { PLAT_SCANCODE_HOME, UITextEditor::MOVE_LINE_START, UITextEditor::MOVE_TEXT_START },
    { PLAT_SCANCODE_END, UITextEditor::MOVE_LINE_END, UITextEditor::MOVE_TEXT_END },
};

bool UITextEdit::onKey(const UIKeyEvent &e)
{
    bool   shift = (e.modifiers & PLAT_MOD_SHIFT) != 0;
    bool   ctrl = (e.modifiers & PLAT_MOD_CTRL) != 0;
    size_t i;
    UIScreen *s = screen();

    if (e.modifiers & PLAT_MOD_ALT) {
        return false;
    }
    /* A key the command table binds is its command's (the keymap's), not one of ours, where
     * shortcuts run (not in a modal dialog), while that command can run: a panel's own
     * (Ctrl+Shift+Right stretches the active panel) leaves the text its key otherwise. */
    if (s && s->commands() && !s->modal()) {
        UICommandId id = s->commands()->findShortcut(e.key, e.modifiers);
        if (!id.empty() && s->commands()->enabled(id)) {
            return false;
        }
    }
    if (ctrl && PLAT_KEY_IS_CHAR(e.key)) {
        for (i = 0; i < CORE_ARRAY_COUNT(CTRL_KEYS); i++) {
            if ((uint32_t)CTRL_KEYS[i].key == UIHotkeyLabel::fold(e.key) &&
                CTRL_KEYS[i].shift == shift) {
                (this->*CTRL_KEYS[i].run)();
                return true;
            }
        }
        return false;
    }
    for (i = 0; i < CORE_ARRAY_COUNT(MOVE_KEYS); i++) {
        if (e.scancode == MOVE_KEYS[i].scancode) {
            _editor.move(ctrl ? MOVE_KEYS[i].ctrlMove : MOVE_KEYS[i].move, shift);
            updated();
            return true;
        }
    }
    switch (e.scancode) {
    case PLAT_SCANCODE_BACKSPACE:
        deleteTo(ctrl ? UITextEditor::MOVE_WORD_BACK : UITextEditor::MOVE_CHAR_BACK);
        return true;
    case PLAT_SCANCODE_DELETE:
        if (shift) {
            cut();
        } else {
            deleteTo(ctrl ? UITextEditor::MOVE_WORD_FORWARD : UITextEditor::MOVE_CHAR_FORWARD);
        }
        return true;
    case PLAT_SCANCODE_INSERT:
        if (ctrl) {
            copy();
        } else if (shift) {
            paste();
        }
        return ctrl || shift;
    default:
        return false;
    }
}

bool UITextEdit::onText(uint32_t codepoint, uint32_t modifiers)
{
    char   utf8[4];
    size_t n;

    /* Text typed with Ctrl/Alt is the echo of a shortcut, not input. */
    if (((modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT)) && !(modifiers & PLAT_MOD_ALTGR)) ||
        isControlChar(codepoint) || _readOnly) {
        return false;
    }
    n = core_utf8_encode(codepoint, utf8);
    insertText(utf8, n, UITextHistory::TYPING);
    return true;
}

bool UITextEdit::onMouse(const UIMouseEvent &e)
{
    switch (e.kind) {
    case UI_MOUSE_DOWN: {
        UITextPos pos = positionAt(e.x, e.y);
        if (e.button != PLAT_MOUSE_LEFT) {
            return false;
        }
        if ((e.modifiers & (PLAT_MOD_ALT | PLAT_MOD_SHIFT)) == (PLAT_MOD_ALT | PLAT_MOD_SHIFT)) {
            _editor.toggleCaret(pos);   /* IntelliJ's: a caret more, or one less */
            updated();
        } else if (e.clicks >= 3) {
            _editor.selectLine(pos);
            updated();
        } else if (e.clicks == 2) {
            _editor.selectWord(pos);
            updated();
        } else {
            moveTo(pos, (e.modifiers & PLAT_MOD_SHIFT) != 0);
            _dragging = true;
        }
        return true;
    }
    case UI_MOUSE_MOVE:
        if (_dragging) {
            moveTo(positionAt(e.x, e.y), true);
        }
        return _dragging;
    case UI_MOUSE_UP: {
        bool was = _dragging;
        _dragging = false;
        return was;
    }
    default:
        return false;
    }
}

/* ---- Edit commands and context menu ------------------------------------ */

struct UITextEdit::EditCommand {
    const char *id;
    void (UITextEdit::*run)();
    bool (UITextEdit::*enabled)() const;
};

enum { EDIT_COMMAND_COUNT = 6 };

const UITextEdit::EditCommand UITextEdit::EDIT_COMMANDS[EDIT_COMMAND_COUNT] = {
    { UI_COMMAND_UNDO, &UITextEdit::undo, &UITextEdit::canUndo },
    { UI_COMMAND_REDO, &UITextEdit::redo, &UITextEdit::canRedo },
    { UI_COMMAND_CUT, &UITextEdit::cut, &UITextEdit::canCut },
    { UI_COMMAND_COPY, &UITextEdit::copy, &UITextEdit::canCopy },
    { UI_COMMAND_PASTE, &UITextEdit::paste, &UITextEdit::canPaste },
    { UI_COMMAND_SELECT_ALL, &UITextEdit::selectAll, &UITextEdit::hasText },
};

int UITextEdit::editCommand(UICommandId id)
{
    size_t i;
    for (i = 0; i < EDIT_COMMAND_COUNT; i++) {
        if (id == EDIT_COMMANDS[i].id) {
            return (int)i;
        }
    }
    return -1;
}

bool UITextEdit::focusCommandState(UICommandId id, bool *enabled) const
{
    int k = editCommand(id);
    if (k < 0) {
        return false;
    }
    *enabled = (this->*EDIT_COMMANDS[k].enabled)();
    return true;
}

void UITextEdit::runFocusCommand(UICommandId id)
{
    int k = editCommand(id);
    if (k >= 0) {
        (this->*EDIT_COMMANDS[k].run)();
    }
}

bool UITextEdit::onContextMenu(int x, int y, bool keyboard)
{
    UIMenu *menu = new UIMenu("");
    CORE_UNUSED(keyboard);
    addEditCommands(menu);
    return UIPopupMenu::show(this, menu, UIPoint(x, y));
}

void UITextEdit::addEditCommands(UIMenu *menu)
{
    menu->addCommand(UI_COMMAND_UNDO);
    menu->addCommand(UI_COMMAND_REDO);
    menu->addSeparator();
    menu->addCommand(UI_COMMAND_CUT);
    menu->addCommand(UI_COMMAND_COPY);
    menu->addCommand(UI_COMMAND_PASTE);
    menu->addSeparator();
    menu->addCommand(UI_COMMAND_SELECT_ALL);
}

PlatCursor UITextEdit::cursorAt(int x, int y) const
{
    CORE_UNUSED(x);
    CORE_UNUSED(y);
    return PLAT_CURSOR_IBEAM;
}
