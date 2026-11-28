#include "ui/widgets/UIFindBar.h"

#include <stdio.h>
#include <string.h>

#include "ui/UILook.h"
#include "ui/widgets/UITextButton.h"

/* What the bar's buttons send (handled by the bar itself). */
#define FIND_NEXT        "find.next"
#define FIND_PREVIOUS    "find.previous"
#define FIND_CLOSE       "find.close"
#define FIND_REPLACE     "find.replace"
#define FIND_REPLACE_ALL "find.replaceAll"

enum { LABEL_CHARS = 8, FIELD_CHARS = 16, STATUS_CHARS = 12 };

static UILabel *fieldLabel(const char *text, UIWidget *field)
{
    UILabel *label = new UILabel(text, field);
    label->setTextSize(LABEL_CHARS, 1);
    return label;
}

UIFindBar::UIFindBar(UICodeEditor *editor)
    : _editor(editor), _rows(new UIBox(UI_VERTICAL)), _find(new UITextInput()),
      _replace(new UITextInput()), _case(new UICheckBox("Match case")),
      _words(new UICheckBox("Words")), _regex(new UICheckBox("Regex")),
      _status(new UILabel("")), _origin(uiTextPos(0, 0)), _replacing(false)
{
    UIBox *find = new UIBox(UI_HORIZONTAL);
    UIBox *replace = new UIBox(UI_HORIZONTAL);

    _find->setTextSize(FIELD_CHARS, 1);
    _replace->setTextSize(FIELD_CHARS, 1);
    _status->setTextSize(STATUS_CHARS, 1);
    find->add(fieldLabel("Find:", _find));
    find->add(_find, 1);
    find->add(_case);
    find->add(_words);
    find->add(_regex);
    find->add(_status);
    find->add(new UITextButton("Previous", FIND_PREVIOUS));
    find->add(new UITextButton("Next", FIND_NEXT));
    find->add(new UITextButton("\xC3\x97", FIND_CLOSE));   /* × */
    replace->add(fieldLabel("Replace:", _replace));
    replace->add(_replace, 1);
    replace->add(new UITextButton("Replace", FIND_REPLACE));
    replace->add(new UITextButton("Replace all", FIND_REPLACE_ALL));
    replace->addStretch();
    _replaceRow = replace;
    _rows->add(find, -1, UI_ALIGN_FILL);
    _rows->add(replace, -1, UI_ALIGN_FILL);
    addChild(_rows);
    setVisible(false);
}

UIFindBar::~UIFindBar()
{
    if (_editor) {
        _editor->setSearch(NULL);
    }
}

/* ---- Opening and closing -------------------------------------------------- */

void UIFindBar::open(bool replace)
{
    UITextPos a = _editor->selectionBegin(), b = _editor->selectionEnd();

    _replacing = replace;
    _replaceRow->setVisible(replace);
    setVisible(true);
    if (a != b && a.line == b.line) {
        CoreStrBuf text;
        core_strbuf_init(&text);
        _editor->buffer().appendText(&text, a, b);
        _find->setText(core_strbuf_cstr(&text));
        core_strbuf_fini(&text);
    }
    _origin = a;
    _editor->setSearch(&_search);
    if (parent()) {
        parent()->layout();
    }
    update();
    showCount();
    _find->setFocus();
    _find->selectAll();
}

void UIFindBar::close()
{
    setVisible(false);
    _editor->setSearch(NULL);
    if (parent()) {
        parent()->layout();
    }
    _editor->setFocus();
}

/* ---- Searching ----------------------------------------------------------- */

void UIFindBar::setPattern(const char *pattern)
{
    _find->setText(pattern);
    update();
}

void UIFindBar::setOptions(const UITextSearchOptions &options)
{
    _case->setState(options.matchCase ? UI_CHECK_ON : UI_CHECK_OFF);
    _words->setState(options.wholeWords ? UI_CHECK_ON : UI_CHECK_OFF);
    _regex->setState(options.regex ? UI_CHECK_ON : UI_CHECK_OFF);
    update();
}

bool UIFindBar::update()
{
    UITextSearchOptions options;
    CoreError           err;
    const UIString     &pattern = _find->text();
    bool                ok;

    options.matchCase = _case->checked();
    options.wholeWords = _words->checked();
    options.regex = _regex->checked();
    ok = _search.setPattern(pattern.cStr(), pattern.length(), options, &err);
    _editor->invalidate();
    if (!ok) {
        _status->setText(err.message);
    }
    return ok;
}

void UIFindBar::showMatch(const UITextSelection &match)
{
    _editor->select(match.anchor, match.cursor);
}

bool UIFindBar::selectionIsMatch(UITextSelection *match)
{
    UITextPos a = _editor->selectionBegin(), b = _editor->selectionEnd();
    return a != b && _search.findNext(_editor->buffer(), a, false, match) &&
           match->anchor == a && match->cursor == b;
}

/* "3 of 12" when a match is selected, "12 results", "No results". */
void UIFindBar::showCount()
{
    UITextSelection match;
    UITextPos       at = _editor->selectionBegin();
    char            text[64];
    int             index = 0, total;

    if (!_search.active()) {
        _status->setText(_find->text().empty() ? "" : _status->text().text().cStr());
        return;
    }
    total = _search.count(_editor->buffer(), selectionIsMatch(&match) ? &at : NULL, &index);
    if (total == 0) {
        snprintf(text, sizeof text, "No results");
    } else if (index > 0) {
        snprintf(text, sizeof text, "%d of %d", index, total);
    } else {
        snprintf(text, sizeof text, "%d results", total);
    }
    _status->setText(text);
}

bool UIFindBar::findNext()
{
    UITextSelection match;
    bool            found = update() && _search.findNext(_editor->buffer(),
                                                         _editor->selectionEnd(), true, &match);
    if (found) {
        showMatch(match);
        _origin = match.anchor;
    }
    showCount();
    return found;
}

bool UIFindBar::findPrevious()
{
    UITextSelection match;
    bool            found = update() && _search.findPrevious(_editor->buffer(),
                                                             _editor->selectionBegin(), true,
                                                             &match);
    if (found) {
        showMatch(match);
        _origin = match.anchor;
    }
    showCount();
    return found;
}

void UIFindBar::replace()
{
    UITextSelection match;
    const UIString &with = _replace->text();

    if (update() && selectionIsMatch(&match)) {
        CoreStrBuf text;
        core_strbuf_init(&text);
        _search.replacement(_editor->buffer().line(match.anchor.line), match.anchor.column,
                            match.cursor.column, with.cStr(), with.length(), &text);
        _editor->replaceSelection(text.data ? text.data : "", text.len);
        core_strbuf_fini(&text);
    }
    findNext();
}

int UIFindBar::replaceAll()
{
    const UIString &with = _replace->text();
    char            text[64];
    int             n = update() ? _editor->replaceAll(_search, with.cStr(), with.length()) : 0;

    snprintf(text, sizeof text, "%d replaced", n);
    _status->setText(text);
    return n;
}

/* ---- Widget -------------------------------------------------------------- */

void UIFindBar::paint(UIPaintContext &ctx)
{
    ctx.look->paintControlBar(ctx, localRect());
}

void UIFindBar::layout()
{
    _rows->setRect(localRect());
}

UISize UIFindBar::preferredSize() const
{
    return _rows->preferredSize();
}

bool UIFindBar::onKey(const UIKeyEvent &e)
{
    bool shift = (e.modifiers & PLAT_MOD_SHIFT) != 0;

    if (e.modifiers & (PLAT_MOD_CTRL | PLAT_MOD_ALT)) {
        return false;
    }
    switch (e.scancode) {
    case PLAT_SCANCODE_RETURN:
    case PLAT_SCANCODE_KP_ENTER:
        if (_replace->hasFocus()) {
            replace();
        } else if (shift) {
            findPrevious();
        } else {
            findNext();
        }
        return true;
    case PLAT_SCANCODE_ESCAPE:
        close();
        return true;
    default:
        return false;
    }
}

/* What each button of the bar does. */
const UIFindBar::Button UIFindBar::BUTTONS[] = {
    { FIND_NEXT, &UIFindBar::next },      { FIND_PREVIOUS, &UIFindBar::previous },
    { FIND_CLOSE, &UIFindBar::close },    { FIND_REPLACE, &UIFindBar::replace },
    { FIND_REPLACE_ALL, &UIFindBar::replaceEvery },
};

bool UIFindBar::onNotify(const UINotification &n)
{
    int i;

    if (n.kind == UI_NOTIFY_CHANGED && n.source == _find) {
        UITextSelection match;
        if (update() && _search.findNext(_editor->buffer(), _origin, true, &match)) {
            showMatch(match);
        }
        showCount();
        return true;
    }
    if (n.kind == UI_NOTIFY_CHANGED && (n.source == _case || n.source == _words ||
                                        n.source == _regex)) {
        _origin = _editor->selectionBegin();
        update();
        showCount();
        return true;
    }
    if (n.kind == UI_NOTIFY_CHANGED && n.source == _replace) {
        return true;
    }
    for (i = 0; n.kind == UI_NOTIFY_COMMAND && i < BUTTON_COUNT; i++) {
        if (n.command == BUTTONS[i].command) {
            (this->*BUTTONS[i].run)();
            return true;
        }
    }
    return false;
}
